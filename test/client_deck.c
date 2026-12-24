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

/* Audio as a sound card would ask for it: by the wall clock, 10 ms at a time. */
static double audio_t0, level; static long blocks; static int silent;
static double heard(void) { return audio_t0+blocks*480./48000; }
static void pump(void) {
    static double last; static Track *was[2]; static int loads[2];
    double now=now_seconds();
    if (!audio_t0) audio_t0=last=now;
    continuous((float)fmin(.1,now-last)); last=now;
    if (!silent) link_tick(now);
    service_remote_library_request();
    apply_pending_cues();
    editor_poll();
    while (heard()<now_seconds()) {
        float out[480*2]; double sum=0;
        engine_render(out,480); blocks++;
        for (int i=0;i<480*2;i++) sum+=fabs(out[i]);
        level=.9*level+.1*sum/(480*2);
    }
    if (!g_touch) {
        atomic_fetch_add(&host->seq,1);
        for (int k=0;k<2;k++) {
            Deck *d=&g_eng.deck[k]; Truth *t=&host->deck[k]; Track *tr=d->track;
            if (tr!=was[k]) { was[k]=tr; loads[k]++; }
            *t=(Truth){.pos=deck_seconds(d),.at=heard(),.speed=d->cur_speed,.playing=d->playing,.loads=loads[k],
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
#define WAIT(expr,limit) ({ double end_=now_seconds()+(limit); while (!(expr) && now_seconds()<end_) pump(); !!(expr); })
static void tap(int b) { press(b); run(.03); release(b); run(.03); }
static void host_does(int what) { int n=atomic_load(&host->done); atomic_store(&host->ask,what); (void)WAIT(atomic_load(&host->done)!=n,5); }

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
    tap(B_B);
    CHECK(!g_ed.open && !editor_local_preview_active(),"B closes the editor");
}

static void client(void) {
    CHECK(WAIT(link_connected() && link_remote_library_count()>=3,10),"connected, the library is here");
    CHECK(load("Kick"),"LOAD: the host has it");
    if (side) test_editor();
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
    if (argc!=3) return 2;
    int layout=atoi(argv[1]); side=atoi(argv[2]);
    host=mmap(NULL,sizeof *host,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANON,-1,0);
    pid_t pid=fork();
    if (pid<0 || host==MAP_FAILED) return 2;
    alarm(150);
    SDL_Init(0);
    g_desktop=1; g_touch=pid==0;
    setenv("OD2_DATA",g_touch?"client":"host",1);
    screen_pick(844,390); setup_paths(g_touch?"empty":"./music");
    engine_open(48000,480,1); load_settings();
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
        fprintf(stderr,"client_deck: layout %d, deck %c: %s\n",layout,'A'+side,failures?"FAILED":"ok");
    } else while (waitpid(pid,&status,WNOHANG)==0) { serve(); pump(); }
    link_stop(); library_close(); engine_close();
    return pid?status!=0:failures!=0;
}
