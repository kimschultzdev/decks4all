/* The client of a library host: its copy of the host's track (headphone cue)
 * and the grid editor on that copy. A real host runs in a second process and
 * writes the true state of its decks to shared memory, so everything here is
 * compared with the host itself, not with what the client believes. */
#define main decks4all_main
#include "../src/main.c"
#undef main
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct {
    double pos, at, speed;            /* seconds in the track at the wall time `at` */
    int playing, loads;
    double loop, bpm, first;
    float trim;
    CueBank cues;
    char title[64];
} Truth;
typedef struct {
    _Atomic unsigned seq;
    Truth deck[2];
    _Atomic int quit, ask, done;      /* ask: something the host's DJ does himself */
} Shared;
static Shared *host;
enum { HOST_LOAD_TONE=1, HOST_PAUSE_SENDING, HOST_SEND };

static int side, failures;            /* the deck this client plays */
#define CHECK(ok,...) do { int pass_=!!(ok); fprintf(stderr,"%s ",pass_?"  ok  ":"  FAIL"); \
    fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); if (!pass_) failures++; } while (0)

/* Audio as a sound card would ask for it: by the wall clock, 10 ms at a time.
 * Or, `live`, from SDL's own audio thread with its dummy driver: that one has
 * the app's real locking and block size, but a clock that is not exact. */
static double audio_t0, level; static long blocks; static int silent, live;
static double heard(void) { return live?now_seconds():audio_t0+blocks*480./48000; }
static double place(int k) { return g_eng.deck[k].track?(live?deck_display_pos(k,now_seconds()):g_eng.deck[k].pos)/g_eng.deck[k].track->rate:0; }
static double level_sum; static long level_n;
static void loudness(const float *out,int n) {
    double sum=0; for (int i=0;i<n*2;i++) sum+=fabs(out[i]);
    level=.9*level+.1*sum/(n*2); level_sum+=sum/(n*2); level_n++;
}
static void audio(void) {
    if (live) { loudness(engine_cue_buffer(),480); return; }
    while (heard()<now_seconds()) { float out[480*2]; engine_render(out,480); blocks++; loudness(out,480); }
}
static void pump(void) {
    static double last; static Track *was[2]; static int loads[2];
    double now=now_seconds();
    if (!audio_t0) audio_t0=last=now;
    audio();
    continuous((float)fmin(.1,now-last)); last=now;
    if (!silent) link_tick(now);
    service_remote_library_request();
    apply_pending_cues();
    editor_poll();
    audio();
    if (!g_touch) {
        atomic_fetch_add(&host->seq,1);
        for (int k=0;k<2;k++) {
            Deck *d=&g_eng.deck[k]; Truth *t=&host->deck[k]; Track *tr=d->track;
            if (tr!=was[k]) { was[k]=tr; loads[k]++; }
            *t=(Truth){.pos=place(k),.at=heard(),.speed=d->cur_speed,.playing=d->playing,.loads=loads[k],
                .loop=d->loop_on && tr?(d->loop_end-d->loop_start)/tr->rate:0,.trim=d->trim_db,.cues=d->cues};
            if (tr) { t->bpm=tr->bpm; t->first=tr->first_beat; snprintf(t->title,sizeof t->title,"%s",tr->title); }
        }
        atomic_fetch_add(&host->seq,1);
    }
    SDL_Delay(4);
}
static Truth truth(void) {
    Truth t; unsigned a,b;
    do { a=atomic_load(&host->seq); t=host->deck[side]; b=atomic_load(&host->seq); } while (a!=b || a&1);
    return t;
}
static void run(double s) { for (double end=now_seconds()+s;now_seconds()<end;) pump(); }
/* A kick is loud or silent depending on when one looks: two whole beats of it. */
static double average(void) { level_sum=level_n=0; run(1); return level_n?level_sum/level_n:0; }
#define WAIT(expr,limit) ({ double end_=now_seconds()+(limit); while (!(expr) && now_seconds()<end_) pump(); !!(expr); })
static void tap(int b) { press(b); run(.03); release(b); run(.03); }
static void host_does(int what) { int n=atomic_load(&host->done); atomic_store(&host->ask,what); (void)WAIT(atomic_load(&host->done)!=n,5); }

static unsigned copy_track(void) { return link_remote_copy_track(); }
static Deck *copy(void) { return &g_eng.deck[side]; }
static int row(const char *title) {
    for (int i=0;i<link_remote_library_count();i++) if (strstr(link_remote_library_entry(i)->rel,title)) return i;
    return -1;
}
/* As the DJ does it: select the row, press A. */
static int load(const char *title) {
    g_ui.browser=1; if (!WAIT(row(title)>=0,5)) return 0;
    g_ui.sel=row(title); tap(B_A);
    return WAIT(!strcmp(truth().title,title),5);
}

static int hot_button(int slot) {
    for (int b=0;b<B_COUNT;b++) if (b!=B_START && mapping_hotcue_slot(LAYER_START,b)==slot) return b;
    return -1;
}
static void editor_hot(int slot,double hold) {
    int b=hot_button(slot);
    press(B_START); run(.03); press(b); run(hold); release(b); run(.03); release(B_START); run(.03);
}
static double edited_bpm, edited_first;
static int same_grid(Truth t) { return fabs(t.bpm-edited_bpm)<.0006 && fabs(t.first-edited_first)<.0006; }
static int host_has_edits(void) { Truth t=truth(); return same_grid(t) && t.cues.mask&2 && fabs(t.cues.hot[1]-7)<.01 && !(t.cues.mask&1); }
static void raw_edit(int command,unsigned track,float v) { link_remote_command(command|side<<8|(track&0x3fffff)<<9,v); }
static void test_edits(void) {
    Truth was=truth();
    g_ui.browser=1; g_ui.sel=row("Other"); tap(B_L2);
    CHECK(WAIT(g_ed.open && g_ed.t && !strcmp(g_ed.t->title,"Other"),3) && !editor_local_preview_active(),"L2 on another row opens that track, on the host");
    tap(B_B); (void)WAIT(!g_ed.open,2); run(.3);
    g_ui.browser=1; g_ui.sel=row("Kick"); tap(B_L2);
    CHECK(g_ed.open && editor_local_preview_active(),"L2 on the loaded track opens the copy");
    if (!g_ed.open) return;
    run(.1); CHECK(fabs(g_ed.t->bpm-was.bpm)<.001,"it starts with the host's grid (%.3f BPM)",g_ed.t->bpm);
    /* two edits of one hot cue while the host's answers are held up */
    editor_seek(6); run(.05); editor_hotcue(4);
    CHECK(WAIT(truth().cues.mask&16,3),"hot cue 5 is on the host"); run(.3);
    host_does(HOST_PAUSE_SENDING); editor_hotcue_delete(4); run(.1); editor_hotcue(4); run(.1); host_does(HOST_SEND); run(1);
    CHECK(truth().cues.mask&16 && g_ed.cues.mask&16,"deleted and set again before the host answers: it is set on both");
    editor_hotcue_delete(4); (void)WAIT(!(truth().cues.mask&16),3); run(.3);
    host_does(HOST_PAUSE_SENDING); editor_hotcue(4); run(.1); editor_hotcue_delete(4); run(.1); host_does(HOST_SEND); run(1);
    CHECK(!(truth().cues.mask&16) && !(g_ed.cues.mask&16),"set and deleted again before the host answers: it is gone on both");
    editor_seek(5); run(.05); editor_hot(0,.1); editor_seek(7); run(.05); editor_hot(1,.1); editor_hot(0,.8);
    for (int i=0;i<5;i++) { tap(B_UP); tap(B_RIGHT); }
    edited_bpm=g_ed.t->bpm; edited_first=g_ed.t->first_beat;
    CHECK(fabs(edited_bpm-was.bpm-.05)<.001,"edited: %.3f BPM, first beat %.4f s, hot cue 2 at 7 s",edited_bpm,edited_first);
    tap(B_B); g_ui.browser=0;
    CHECK(WAIT(host_has_edits(),3),"the host has all of it (%.3f BPM, %.4f s, cue at %.2f s)",truth().bpm,truth().first,truth().cues.hot[1]);
    run(1); CHECK(host_has_edits() && fabs(copy()->track->bpm-edited_bpm)<.001,"and it stays that way on both");
    /* half an edit, and one for a track that is gone, must not touch anything */
    raw_edit(LINK_CMD_EDIT_FIRST,copy_track(),.3f); run(.2);
    raw_edit(LINK_CMD_EDIT_BPM,copy_track()+1,99); raw_edit(LINK_CMD_EDIT_FIRST,copy_track(),.3f); run(.2);
    raw_edit(LINK_CMD_EDIT_BPM,copy_track(),99); raw_edit(LINK_CMD_EDIT_FIRST,copy_track()+1,.3f); run(.2);
    raw_edit(LINK_CMD_EDIT_FIRST,copy_track(),.3f); raw_edit(LINK_CMD_EDIT_HOT+1,copy_track()+1,-1); run(.3);
    CHECK(host_has_edits(),"incomplete or outdated edits are ignored");
}
static void test_editor(void) {
    CHECK(WAIT(copy()->track && atomic_load(&copy()->track->analysed)==1 && atomic_load(&copy()->track->decode_state)==1,20),"the client has its copy, with a grid");
    g_ui.browser=1; g_ui.sel=row("Kick"); tap(B_L2);
    CHECK(g_ed.open && editor_local_preview_active(),"L2 opens the editor on the copy");
    if (!g_ed.open) return;
    double beat=60/g_ed.t->bpm;
    editor_seek(1); run(.05); double p=editor_pos();
    CHECK(fabs(p-1)<.01,"the editor shows its own playhead (%.2f s, is at 1.00)",p);
    p=round((1-g_ed.t->first_beat)/beat)*beat+g_ed.t->first_beat;
    for (int i=0;i<3;i++) tap(B_R1);
    CHECK(fabs(editor_pos()-p-12*beat)<.01,"R1 three times moves 12 beats (%.2f of %.2f)",(editor_pos()-p)/beat,12.);
    p=editor_pos(); level=0; tap(B_START); run(.5);
    CHECK(g_eng.ed_playing && editor_pos()>p+.3 && level>.001,"START plays it (%.2f s on, level %.3f)",editor_pos()-p,level);
    tap(B_START);
    CHECK(!g_eng.ed_playing,"START again stops it");
    editor_seek(5); run(.05); editor_hot(0,.1);
    CHECK(g_ed.cues.mask&1 && fabs(g_ed.cues.hot[0]-5)<.01,"START + a hot cue button sets it at the playhead (%.2f, is at 5.00)",g_ed.cues.hot[0]);
    editor_hot(0,.8);
    CHECK(!(g_ed.cues.mask&1),"holding that button deletes it");
    int hb=hot_button(0); editor_hot(0,.1); int set=g_ed.cues.mask&1;
    press(B_START); run(.03); press(hb); SDL_Delay(750); release(hb); run(.03); release(B_START); run(.03);
    CHECK(set && !(g_ed.cues.mask&1),"also when no frame was drawn meanwhile");
    double bpm=g_ed.t->bpm, first=g_ed.t->first_beat, stood=editor_pos();
    for (int i=0;i<8;i++) { editor_hot(i,.1); editor_hot(i,.8); }
    CHECK(!g_ed.cues.mask,"so do the other seven");
    CHECK(g_ed.t->bpm==bpm && g_ed.t->first_beat==first && editor_pos()==stood,"and none of them moves the grid or the playhead (%+.3f BPM, %+.1f ms, %+.2f s)",
        g_ed.t->bpm-bpm,(g_ed.t->first_beat-first)*1000,editor_pos()-stood);
    tap(B_B);
    CHECK(!g_ed.open && !editor_local_preview_active(),"B closes the editor");
}

static int order(const void *a,const void *b) { double x=*(double *)a,y=*(double *)b; return (x>y)-(x<y); }
/* Do the headphones play what the host plays? After half a second to settle,
 * the median over one second: one stall of this machine is not an error. */
static void follows(const char *what) {
    static double e[2000]; int n=0, stopped=0; Truth t=truth();
    run(.5);
    for (double end=now_seconds()+1;now_seconds()<end && n<2000;) {
        pump(); t=truth();
        if (copy()->playing!=t.playing) { stopped++; continue; }
        double d=place(side)-t.pos-(t.playing?(heard()-t.at)*t.speed:0);
        if (t.loop) d-=t.loop*round(d/t.loop);
        e[n++]=fabs(d);
    }
    qsort(e,n,sizeof *e,order);
    double m=n?e[n/2]:99;
    CHECK(m<.04 && stopped<=n/10,"%s: the copy is %.0f ms off the host's %.2f s, %s",what,m*1000,t.pos,stopped>n/10?"but one of them stands still":t.playing?"both play":"both wait");
}
static void act(int a) { mapping_action(a,1); run(.03); mapping_action(a,0); }
static int has_copy(const char *title) {
    static unsigned last; int ok=WAIT(!strcmp(truth().title,title) && link_remote_copy_serial()!=last && cue_copy_current() && atomic_load(&copy()->track->decode_state)==1,15);
    last=link_remote_copy_serial(); return ok;
}
static void test_cue(void) {
    CHECK(has_copy("Kick"),"the client gets a copy");
    if (!copy()->track) return;
    run(.3); CHECK(!truth().playing && !copy()->playing,"it waits, as the host's deck does");
    act(ACT_A_PFL); CHECK(WAIT(g_eng.pfl[side],2),"the CUE button turns the headphones on");
    act(ACT_A_PLAY); follows("PLAY");
    double loud=average(); CHECK(loud>.001,"it is heard (level %.3f)",loud);
    int bass=side*5+3, others=!side*5+3;               /* channels as on the host: gain, high, mid, low, volume */
    mixer_set(others,0); run(.6); double same=average(); mixer_set(others,.5f);
    mixer_set(bass,0); run(.6); double cut=average(); mixer_set(bass,.5f);
    CHECK(same>loud*.5 && cut<loud*.3,"this deck's EQ works on it, the other deck's does not (level %.3f, %.3f)",cut,same);
    act(ACT_A_JUMP_FWD); follows("beat jump");
    act(ACT_A_JUMP_BACK); act(ACT_A_JUMP_BACK); follows("two jumps back");
    link_remote_command(LINK_CMD_TEMPO,.05f); follows("tempo +5 %");
    act(ACT_A_LOOP); follows("loop"); act(ACT_A_LOOP_HALF); act(ACT_A_LOOP_HALF); follows("a shorter loop");
    act(ACT_A_LOOP); follows("loop off");
    int loads=truth().loads; Track *was=copy()->track;
    g_ui.browser=1; g_ui.sel=row("Other"); tap(B_A); follows("LOAD while it plays");
    CHECK(truth().loads==loads && copy()->track==was,"the host refuses it, and the client keeps its copy");
    g_ui.browser=0; act(ACT_A_PLAY); follows("PAUSE");
    act(ACT_A_PLAY); (void)WAIT(truth().playing && remote_decks[side].playing,3);
    g_ui.browser=1; g_ui.sel=row("Other"); tap(B_A); run(.4); g_ui.browser=0;
    act(ACT_A_PLAY); (void)WAIT(!truth().playing,3); host_does(HOST_LOAD_TONE); run(.7);
    CHECK(!strcmp(truth().title,"Tone") && link_remote_copy_state()!=1,"refused, and then the host's DJ loads something: that is not this LOAD");
    CHECK(load("Kick") && has_copy("Kick"),"LOAD again"); g_ui.browser=0;
    act(ACT_A_PLAY); (void)WAIT(truth().playing && remote_decks[side].playing,3);
    g_ui.browser=1; g_ui.sel=row("Other"); mapping_action(ACT_A_PLAY,1); mapping_action(ACT_A_PLAY,0); press(B_A); release(B_A);
    CHECK(WAIT(!strcmp(truth().title,"Other"),3) && has_copy("Other"),"PAUSE and at once LOAD: the host has stopped, so it loads"); g_ui.browser=0;
    CHECK(load("Kick") && has_copy("Kick"),"and back"); g_ui.browser=0;
    mixer_set(!side*5,.75f); CHECK(WAIT(fabs(host->deck[!side].trim-6)<.1,3),"the other deck's GAIN is at +6 dB");
    CHECK(load("Other") && has_copy("Other"),"the next track, and its copy"); g_ui.browser=0;
    run(.5); CHECK(fabs(host->deck[!side].trim-6)<.1,"that GAIN is still there on the host (%+.1f dB)",host->deck[!side].trim);
    act(ACT_A_PLAY); follows("PLAY that");
    host_does(HOST_PAUSE_SENDING); run(.7);
    CHECK(copy()->playing,"0.7 s without WiFi: the headphones play on");
    host_does(HOST_SEND); follows("WiFi is back");
    host_does(HOST_PAUSE_SENDING); (void)WAIT(!link_connected(),5); run(.1);
    CHECK(copy()->playing==(g_set.single==2),"the host is gone: %s",g_set.single==2?"the copy plays on":"the copy stops");
    if (g_set.single==2) { act(ACT_A_PLAY); CHECK(!copy()->playing,"and PLAY works on it"); }
    host_does(HOST_SEND); CHECK(WAIT(link_connected(),5),"it is back"); follows("reconnected");
    act(ACT_A_PLAY); run(.3);
    host_does(HOST_LOAD_TONE); run(.5); act(ACT_A_PLAY); run(1);
    CHECK(truth().playing && !copy()->playing,"the host's DJ loads another track: the old copy is not heard");
    act(ACT_A_PLAY); run(.3);
}
static void client(void) {
    CHECK(WAIT(link_connected() && link_remote_library_count()>=3,10),"connected, the library is here");
    CHECK(load("Kick"),"LOAD: the host has it");
    if (side) { test_editor(); test_edits(); }
    test_cue();
    CHECK(load("Kick") && has_copy("Kick") && WAIT(truth().bpm>0,10),"the first track, loaded again"); g_ui.browser=0;
    if (side) { run(.3); CHECK(host_has_edits(),"its edits were saved on the host"); }
    /* This device's own track in that deck, then the same host again. */
    if (!truth().playing) act(ACT_A_PLAY);
    follows("PLAY before leaving");
    link_change(3,1); run(.1);
    char p[1200]; snprintf(p,sizeof p,"%s/../music/Tone.wav",g_music);
    Track *own=track_load(p,g_eng.rate,g_cache,1); deck_load(copy(),own);
    CHECK(WAIT(atomic_load(&own->decode_state)==1,10),"left the host, and loaded a track of its own");
    link_change(3,1); CHECK(WAIT(link_connected() && link_remote_copy_state()==1,10),"back at the host"); run(1);
    CHECK(copy()->track==own && !copy()->follow && !copy()->playing,"it is not taken for the host's track");
    /* And on alone, from the middle of following. */
    if (truth().playing) { act(ACT_A_PLAY); run(.3); }
    CHECK(load("Other") && has_copy("Other"),"another copy"); g_ui.browser=0;
    act(ACT_A_PLAY); follows("PLAY once more");
    link_change(3,1); g_set.sharing=0; g_set.single=1; g_set.wifi_topology=0; g_set.role=0; map_single=1; run(.3);
    CHECK(!g_eng.deck[0].follow && !g_eng.deck[1].follow && !copy()->playing,"alone: no deck follows a host any more");
    deck_load(&g_eng.deck[0],track_load(p,g_eng.rate,g_cache,1)); (void)WAIT(atomic_load(&g_eng.deck[0].track->decode_state)==1,10);
    level=0; act(ACT_A_PLAY); run(.5);
    CHECK(g_eng.deck[0].playing && level>.01,"and its own deck is heard on the master (level %.3f)",level);
}
static void serve(void) {
    int what=atomic_exchange(&host->ask,0);
    if (what==HOST_LOAD_TONE) {
        char p[1200]; snprintf(p,sizeof p,"%s/Tone.wav",g_music);
        deck_load(&g_eng.deck[side],track_load(p,g_eng.rate,g_cache,1)); g_pending_cue[side]=1;
    } else if (what) silent=what==HOST_PAUSE_SENDING;
    if (what) atomic_fetch_add(&host->done,1);
}
int main(int argc,char **argv) {
    if (argc<3) return 2;
    live=argc>3; if (live) setenv("SDL_AUDIODRIVER","dummy",1);
    int layout=atoi(argv[1]); side=atoi(argv[2]);
    host=mmap(NULL,sizeof *host,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANON,-1,0);
    pid_t pid=fork();
    if (pid<0 || host==MAP_FAILED) return 2;
    alarm(150);
    SDL_Init(live?SDL_INIT_AUDIO:0);
    g_desktop=1; g_touch=pid==0;
    setenv("OD2_DATA",g_touch?"client":"host",1);
    screen_pick(844,390); setup_paths(g_touch?"empty":"./music");
    engine_open(48000,live?1024:480,!live); load_settings();
    g_ui.zoom=6; g_set.single=layout;
    if (layout==2) { g_set.sharing=3; g_set.wifi_topology=0; g_set.role=g_touch?side:0; }
    else g_set.wifi_topology=g_touch?side+2:1;
    configure_host_layout();
    map_single=layout_single_deck();
    ui_apply_look(); mapping_load(g_data);
    library_setup(); library_open(g_music,g_cache,g_eng.rate);
    link_change(3,1);
    int status=0;
    if (!pid) {
        client();
        fprintf(stderr,"client_deck: layout %d, deck %c%s: %s\n",layout,'A'+side,live?", live audio":"",failures?"FAILED":"ok");
    } else while (waitpid(pid,&status,WNOHANG)==0) { serve(); pump(); }
    link_stop(); library_close(); engine_close();
    return pid?status!=0:failures!=0;
}
