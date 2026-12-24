/* Local integration test. Two distinct UDP endpoints and synthetic deck clocks. */
#include "../src/od2.h"
#include <math.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
Engine g_eng;
UiState g_ui;
unsigned library_revision=1;
double now_seconds(void) { return SDL_GetTicks()*.001; }
double deck_length(const Deck *d) { return 60; }
double deck_display_pos(int k,double now) { (void)now; return g_eng.deck[k].pos; }
Library g_lib;
int g_desktop, g_touch;
Settings g_set;
unsigned track_next_serial(void) { static unsigned serial; return ++serial; }
int key_resolve(const char *tag,int detected) { return detected; }
int fav_is(const char *path) { return 0; }
int library_played(const char *path) { return 0; }
int library_row_discplay(const char *path, int duration) { (void)path; (void)duration; return 0; }
/* No physical MIDI clock in the loopback harness. */
double midi_clock_bpm(void) { return 0; }
int midi_clock_running(void) { return 0; }
void midi_clock_send_tick(double now) { (void)now; }
Editor g_ed;
static int edit_opened,edit_buttons,edit_hot;
void remote_grid_open(const char *path) { if(!strcmp(path,"item1")) { edit_opened++; g_ed.open=1; g_ed.t=g_eng.deck[0].track; } }
void remote_grid_button(int encoded) { edit_buttons=encoded; }
void editor_close(void) { g_ed.open=0; g_ed.t=NULL; }
void editor_seek(double seconds) { g_eng.ed_pos=seconds*48000; }
void editor_hotcue(int slot) { edit_hot=slot+1; }
void editor_hotcue_delete(int slot) { edit_hot=-(slot+1); }
void editor_client_grid(Deck *d,double bpm,double downbeat) { (void)d; (void)bpm; (void)downbeat; }
void editor_client_hotcue(Deck *d,int slot,double seconds) { (void)d; (void)slot; (void)seconds; }
void engine_lock(void) {}
void engine_unlock(void) {}
void ui_toast(const char *s,...) { fprintf(stderr,"%s\n",s); }
void master_manual(float v) { g_eng.master_db=v; }
void deck_trim(Deck *d,float v) { d->trim_db=v; }
void deck_play(Deck *d) { d->playing=!d->playing; }
void deck_seek_seconds(Deck *d,double s) { d->pos=s*d->track->rate; }
void deck_cue_down(Deck *d) { d->cue_preview=1; }
void deck_cue_up(Deck *d) { d->cue_preview=0; }
void deck_beat_jump(Deck *d,double beats) { d->pos+=beats*24000; }
void deck_sync_toggle(Deck *d) { d->sync=!d->sync; }
void deck_keylock_toggle(Deck *d) { d->keylock=!d->keylock; }
void deck_hpf_toggle(Deck *d) { d->hpf_lock=!d->hpf_lock; }
void deck_tempo_reset(Deck *d) { d->tempo=0; }
void deck_tempo_nudge(Deck *d,double delta) { d->tempo+=delta; }
void deck_hot(Deck *d,int i) { d->last_hot=i; }
void deck_loop_scale(Deck *d,float f) { d->loop_beats*=f; }
void deck_loop_toggle(Deck *d) { d->loop_on=!d->loop_on; }
double deck_bpm(const Deck *d) { return g_set.role ? 125 : 128; }
double deck_beat_phase(const Deck *d) { return .375; }
int deck_has_grid(const Deck *d) { return 1; }
/* What link.c needs from the rest of the app. The copies of tracks for the
 * headphone cue are not part of this test. */
int editor_local_preview_active(void) { return 0; }
void remote_copy_start(int host) { (void)host; }
void remote_copy_stop(void) {}
void remote_copy_set_cache(const char *cache) { (void)cache; }
void remote_copy_request(const struct sockaddr_in *peer,int slot,int index,unsigned revision,int deck) {
    (void)peer; (void)slot; (void)index; (void)revision; (void)deck;
}
const char *od2_music_dir(void) { return "music"; }
int library_view_of(const char *root) { (void)root; return VIEW_FOLDER; }
/* The music folder has one folder in it, "item0", and that has 270 rows. */
int library_scan_remote(const char *root,const char *cache,int rate,RemoteLibEntry **out,char (**paths)[1024],int *count) {
    (void)cache; (void)rate;
    int inside=!strcmp(root,"item0"), n=inside?270:1;
    *out=calloc(n,sizeof **out); *paths=calloc(n,sizeof **paths);
    if (!*out || !*paths) return *count=0;
    for (int i=0;i<n;i++) {
        RemoteLibEntry *e=*out+i;
        e->kind=i ? LIB_TRACK : inside ? LIB_UP : LIB_DIR; e->key=(uint32_t)-1;
        snprintf(e->title,sizeof e->title,"item%d",i); snprintf(e->rel,sizeof e->rel,"item%d",i);
        snprintf((*paths)[i],sizeof (*paths)[i],"item%d",i);
    }
    return *count=n;
}
static int host_test(void) {
    int who=0;
    for (int j=1;j<=2;j++) {
        pid_t pid=fork();
        if (pid<0) return 1;
        if (!pid) { who=j; break; }
    }
    /* Both Mac and iPhone use the desktop window path. Only the phones
     * have the touch UI. Exercise the previous iPhone HOST setting. */
    g_desktop=1; g_touch=who!=0;
    g_set.single=3; g_set.role=who==2; g_set.dj_player=2;
    g_set.sharing=3; g_set.session=0; g_set.wifi_topology=who ? 1 : 0;
    configure_host_layout();
    if (g_set.wifi_topology!=who+1 || library_host()!=!who || remote_library_client()!=!!who) return 1;
    if (who) {
        link_change(0,1);
        if (g_set.wifi_topology!=4-who) return 1;
        link_change(0,1);
    }
    g_eng.rate=48000;
    static LibEntry entries[270];
    static Track tracks[2];
    static uint8_t waves[2][9000*NBANDS];
    for(int k=0;k<2;k++) {
        for(int x=0;x<9000*NBANDS;x++) waves[k][x]=(x+37*k)%251;
        tracks[k].rate=48000; tracks[k].wave=waves[k]; tracks[k].wave_cols=9000;
        tracks[k].analysed=1; tracks[k].bpm=127.5+k;
        tracks[k].first_beat=k ? .251 : -.012; tracks[k].bar_phase=k+1;
        snprintf(tracks[k].title,sizeof tracks[k].title,"Track %d",k);
        if(!who) g_eng.deck[k].track=&tracks[k];
    }
    for(int j=0;j<270;j++) snprintf(entries[j].rel,sizeof entries[j].rel,"item%d",j);
    entries[0].kind=LIB_DIR;
    g_lib.mu=SDL_CreateMutex(); g_lib.e=entries; g_lib.n=!who;
    link_change(3,1);
    char player[16];
    link_value(0,player,sizeof player);
    int requests=0;
    int ok=link_active() && g_set.wifi_topology==who+1 && assigned_deck_b()==(who==2)
        && !strcmp(player,who==0?"HOST":who==1?"DECK A":"DECK B");
#ifdef OD2_BONJOUR_TEST
    /* Allow time for DNS-SD registration before exercising timed inputs. */
    for (int i=0;i<800 && !link_connected();i++) {
        link_tick(now_seconds());
        SDL_Delay(10);
    }
    ok &= link_connected();
#endif
    for (int i=0;i<410;i++) {
        link_tick(SDL_GetTicks()/1000.);
        if(i==120 && who) {
            link_remote_command(LINK_CMD_CUE_DOWN,0);
            link_remote_command(LINK_CMD_CUE_UP,0);
            link_remote_command(LINK_CMD_JUMP,who==1?4:8);
            link_remote_command(LINK_CMD_SYNC,0);
            link_remote_command(LINK_CMD_MT,0);
            link_remote_command(LINK_CMD_PFL,0);
            g_eng.deck[0].jog=who*.25f;
            g_eng.deck[0].fx_amt[who-1]=.75f;
        }
        if(i==205 && !who) g_eng.deck[0].cur_speed=12;
        if(i==240 && who==1) {
            double before=remote_seconds(0);
            SDL_Delay(5);
            fprintf(stderr,"jog before %.4f after %.4f speed %.3f\n",before,remote_seconds(0),remote_decks[0].cur_speed);
            ok &= remote_seconds(0)>before+.03;
        }
        if(i==275 && who==1) link_remote_command(LINK_CMD_GRID_OPEN,1);
        if(i==305 && who==1) link_remote_command(LINK_CMD_GRID_BUTTON,37);
        if(i==330 && who==1) link_remote_command(LINK_CMD_GRID_HOT_SET,3);
        if(i==370 && who==1) link_remote_command(LINK_CMD_GRID_CLOSE,0);
        if(i==355 && !who) ok &= edit_opened==1 && edit_buttons==37 && edit_hot==4;
        if(i==355 && who==1) { fprintf(stderr,"grid open %d cols %d title %s\n",g_ed.open,g_ed.t?g_ed.t->wave_cols:0,g_ed.t?g_ed.t->title:"-"); ok &= g_ed.open && g_ed.t && !strcmp(g_ed.t->title,"Track 0")
            && g_ed.t->wave_cols==9000 && !memcmp(g_ed.t->wave,waves[0],sizeof waves[0]);
        }
        if(i==250 && !who) for(int k=0;k<2;k++) {
            float jog=0,fx[2]={0};
            link_sticks(k,&jog,fx);
            Deck *d=&g_eng.deck[k];
            ok &= fabs(jog-(k+1)*.25)<.001 && fabs(fx[k]-.75)<.001 &&
                d->sync && d->keylock && g_eng.pfl[k] && !d->cue_preview &&
                d->pos==96000*(k+1);
        }
        if (i==90 && who) link_remote_library_request(0,who-1);
        if (!who && link_remote_library_take_request()==0) {
            /* each controller opens the folder in its own view of the library */
            int owner=link_remote_library_request_client();
            requests|=1<<link_remote_library_request_deck();
            client_lib_navigate(owner,client_lib_path(owner,0));
        }
        if (i==70 && who) mixer_set(who==1?4:9,who*.25f);
        SDL_Delay(10);
    }
    char status[80]; link_value(4,status,sizeof status);
    fprintf(stderr,"role %d %s library %d mixer %.2f %.2f\n",who,status,
            link_remote_library_count(),mixer_value(4),mixer_value(9));
    if (!who) ok &= requests==3;
    if(who) {
        for(int k=0;k<2;k++) {
            Track *t=remote_decks[k].track;
            ok &= t && t->wave_cols==9000 && !memcmp(t->wave,waves[k],sizeof waves[k])
                && t->bar_phase==tracks[k].bar_phase
                && fabs(t->bpm-tracks[k].bpm)<.0001
                && fabs(t->first_beat-tracks[k].first_beat)<.0001
                && !strcmp(t->title,tracks[k].title);
        }
        for(int j=0;j<270;j++) {
            const RemoteLibEntry *r=link_remote_library_entry(j);
            ok &= r && !strcmp(r->title,entries[j].rel);
        }
    }
    ok &= link_connected() && (who ? link_remote_library_count()==270 : strstr(status,"A + B")!=NULL)
        && fabs(mixer_value(4)-.25)<.001 && fabs(mixer_value(9)-.5)<.001;
    link_change(3,1);
    ok &= !link_active();
    SDL_DestroyMutex(g_lib.mu);
    if (!who) for (int j=0;j<2;j++) { int s; ok &= wait(&s)>0 && s==0; }
    return !ok;
}
static int double_test(int slot) {
    pid_t child=fork();
    if(child<0) return 1;
    g_set.single=4;
    g_set.wifi_topology=child?1:slot+2;
    /* The same explicit assignment must survive on a handheld and phone. */
    g_desktop=child!=0; g_touch=0;
    configure_host_layout();
    if (g_set.wifi_topology!=(child?1:slot+2)) return 1;
    g_desktop=1; g_touch=child==0;
    g_eng.rate=48000;
    g_lib.mu=SDL_CreateMutex();
    link_change(3,1);
    int ok=link_active() && library_host()==!!child && remote_library_client()==!child &&
           g_set.wifi_topology==(child?1:slot+2);
    for(int i=0;i<170;i++) {
        link_tick(now_seconds());
        if(!child && i==65) {
            link_remote_command(LINK_CMD_PLAY,0);
            link_remote_command(LINK_CMD_HPF|0x100,0);
            g_eng.deck[0].fx_amt[0]=.25f;
            g_eng.deck[1].fx_amt[1]=.75f;
            g_eng.deck[1].jog=-.5f;
            g_eng.fx_type[1][1]=FX_ECHO;
        }
        if(!child && i==115) {
            g_eng.deck[0].fx_amt[0]=g_eng.deck[1].fx_amt[1]=0;
            g_eng.deck[1].jog=0;
        }
        if(child && (i==100 || i==150)) for(int k=0;k<2;k++) {
            float jog=0,fx[2]={0};
            link_sticks(k,&jog,fx);
            if(k) ok &= g_eng.fx_type[1][1]==(i==100?FX_ECHO:FX_OFF);
            fprintf(stderr,"slot %d deck %d jog %.2f FX %.2f %.2f\n",slot,k,jog,fx[0],fx[1]);
            ok &= fabs(jog-(i==100 && k?-.5:0))<.001 &&
                  fabs(fx[k]-(i==100?(k?.75:.25):0))<.001 && fx[!k]==0 &&
                  g_eng.deck[k].playing==!k && g_eng.deck[k].hpf_lock==k;
        }
        SDL_Delay(10);
    }
    ok &= link_connected();
    link_stop();
    SDL_DestroyMutex(g_lib.mu);
    if(child) { int s; ok &= waitpid(child,&s,0)==child && s==0; }
    return !ok;
}
int main(int argc,char **argv) {
    if(argc>1 && !strcmp(argv[1],"double")) return double_test(argc>2);
    if (argc>1 && !strcmp(argv[1],"host")) return host_test();
    (void)argv;
    int audio_blocks=0;
    g_eng.rate=48000; g_set.wireless=argc>1;
    pid_t child=fork();
    if (child<0) return 1;
    g_set.single=2; g_set.role=child==0;
    g_eng.deck[0].playing=1;
    g_eng.deck[0].volume=.8f;
    link_change(3,1);
    if (!link_active()) return 1;
    for (int i=0;i<120;i++) {
        if (i==55) {
            if (child) g_eng.deck[1].trim_db=3;
            else g_eng.xfade=.75f;
        }
        link_tick(SDL_GetTicks()/1000.);
        float pcm[960];
        for (int j=0;j<960;j++) pcm[j]=child?.125f:.25f;
        link_audio(pcm,480);
        if (fabs(pcm[100]-.375)<.001) audio_blocks++;
        SDL_Delay(10);
    }
    int ok=link_connected() && g_eng.peer_playing && g_eng.peer_bpm==(child?125:128)
        && g_eng.peer_phase==.375 && fabs(g_eng.xfade-.75)<.001 && fabs(g_eng.deck[!!child].trim_db-3)<.001;
    fprintf(stderr,"player %d connected=%d bpm=%.2f phase=%.3f cross=%.2f trim=%.1f\n",g_set.role,link_connected(),g_eng.peer_bpm,g_eng.peer_phase,g_eng.xfade,g_eng.deck[!!child].trim_db);
    if (child) {
        fprintf(stderr,"Wireless master blocks with both players: %d\n",audio_blocks);
        /* Even a legacy wireless setting must leave PCM local. */
        ok &= audio_blocks==0;
    }
    link_tick(SDL_GetTicks()/1000.+2);
    link_tick(SDL_GetTicks()/1000.+4);
    ok &= !link_connected();
    link_stop();
    if (child) { int status=0; waitpid(child,&status,0); ok &= status==0; }
    return !ok;
}
