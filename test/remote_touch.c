/* Exercise the real browser, waveform hit areas, command transport and host
 * audio engine in separate processes, with no audio device or music library. */
#define main decks4all_main
#include "../src/main.c"
#undef main
#include <unistd.h>
#include <sys/wait.h>
#include <assert.h>

static void pump(void) {
    continuous(.01f);
    link_tick(now_seconds());
    service_remote_library_request();
    apply_pending_cues();
    if (!g_touch) {
        float audio[480*2];
        engine_render(audio,480);
    }
    SDL_Delay(10);
}
#define WAIT_FOR(expr) do { \
    for (int tries=0;tries<400 && !(expr);tries++) pump(); \
    assert(expr); \
} while(0)

static void tap(int kind,int arg,int right) {
    ui_draw(g_shot_r);
    for (int y=12;y<SCREEN_H;y+=16) {
        for (int x=right?SCREEN_W/2:0;x<SCREEN_W;x+=8) {
            int index;
            if (ui_browser_hit(x,y,&index)==kind && index==arg) {
                browser_click(x,y,1,1);
                return;
            }
        }
    }
    assert(0 && "missing browser target");
}
static void finger(int type,float x,float y) {
    SDL_TouchFingerEvent e={.type=type,.touchId=1,.fingerId=2,.x=x,.y=y,.timestamp=SDL_GetTicks()};
    wave_touch(&e);
    pump();
}
static void controller(int side) {
    WAIT_FOR(link_connected() && link_remote_library_count()==2);
    screenshot("library.png");
    for(int t=1;t<=5;t++) {
        tap(HIT_TAB,t%5,0);
        WAIT_FOR(link_remote_tab()==t%5);
    }
    WAIT_FOR(link_remote_library_count()==2);
    assert(link_remote_library_entry(1)->kind==LIB_DIR);
    tap(HIT_ROW,1,0);
    WAIT_FOR(link_remote_library_count()==2 && link_remote_library_entry(1)->kind==LIB_TRACK);
    assert(!strcmp(link_remote_library_entry(1)->rel,"Tone.wav"));
    screenshot("tracks.png");
    tap(HIT_ROW,1,side);
    Deck *d=&remote_decks[side];
    WAIT_FOR(!g_ui.browser && deck_ready(d) && d->track->wave_cols>0);
    if (g_set.single==2 || (g_set.single==3 && side==1)) {
        int local_deck=assigned_deck_b();
        WAIT_FOR(g_eng.deck[local_deck].track);
        assert(strstr(g_eng.deck[local_deck].track->path,"/remote/") != NULL);
        g_eng.pfl[local_deck]=1;
        deck_play(&g_eng.deck[local_deck]);
        float master[480*2];
        engine_render(master,480);
        const float *cue=engine_cue_buffer();
        double master_level=0, cue_level=0;
        for (int i=0;i<480*2;i++) { master_level+=fabs(master[i]); cue_level+=fabs(cue[i]); }
        /* On the library-sharing client, the stereo device output is the
         * local headphone cue bus; the host remains the master renderer. */
        assert(master_level > 0.001 && cue_level > 0.001);
        g_ui.browser=1; g_ui.sel=1; browser_press(B_L2);
        assert(g_ed.open && !g_ed.remote && g_ed.t && local_grid_preview);
        int editor_was_playing=g_eng.ed_playing;
        press(B_START); release(B_START);
        assert(g_ed.open && !g_ed.remote && g_eng.ed_playing != editor_was_playing);
        float preview_out[480*2];
        engine_render(preview_out,480);
        cue=engine_cue_buffer(); cue_level=0; master_level=0;
        for (int i=0;i<480*2;i++) { master_level+=fabs(preview_out[i]); cue_level+=fabs(cue[i]); }
        assert(master_level > 0.001 && cue_level > 0.001);
        editor_toggle_play();
        editor_close(); local_grid_preview=0; g_ui.browser=0;
    }
    assert(!remote_decks[!side].track);
    screenshot("wave.png");
    int y=0, slot=layout_single_deck()?0:side;
    double span;
    while(y<SCREEN_H && ui_wave_hit(SCREEN_W/2,y,&span)!=slot) y++;
    assert(y<SCREEN_H);
    float fy=(y+4.f)/SCREEN_H;
    double initial=deck_seconds(d);
    finger(SDL_FINGERDOWN,.7f,fy);
    finger(SDL_FINGERMOTION,.6f,fy);
    finger(SDL_FINGERMOTION,.45f,fy);
    finger(SDL_FINGERUP,.45f,fy);
    WAIT_FOR(fabs(deck_seconds(d)-initial-.25*span)<.01);
    finger(SDL_FINGERDOWN,.4f,fy);
    finger(SDL_FINGERMOTION,.5f,fy);
    finger(SDL_FINGERUP,.5f,fy);
    WAIT_FOR(fabs(deck_seconds(d)-initial-.15*span)<.01);
    mapping_action(slot?ACT_B_PLAY:ACT_A_PLAY,1);
    mapping_action(slot?ACT_B_PLAY:ACT_A_PLAY,0);
    WAIT_FOR(d->playing);
    finger(SDL_FINGERDOWN,.75f,fy);
    for(int i=1;i<=8;i++) finger(SDL_FINGERMOTION,.75f-.06f*i,fy);
    WAIT_FOR(d->cur_speed>1.06);
    for(int i=1;i<=8;i++) finger(SDL_FINGERMOTION,.27f+.06f*i,fy);
    WAIT_FOR(d->cur_speed<.94 && d->cur_speed>.8);
    finger(SDL_FINGERUP,.75f,fy);
    WAIT_FOR(fabs(d->cur_speed-1)<.001);
    fprintf(stderr,"Shared tabs, folder, load, seek and jog passed for %c, layout %d\n",'A'+side,g_set.single);
}
int main(int argc,char **argv) {
    assert(argc==3);
    int layout=atoi(argv[1]),side=atoi(argv[2]);
    pid_t pid=fork();
    assert(pid>=0);
    alarm(30);
    SDL_Init(0);
    g_desktop=1; g_touch=pid==0;
    setenv("OD2_DATA",g_touch?"phone":"host",1);
    screen_pick(844,390);
    setup_paths(g_touch?"empty":"./music");
    engine_open(48000,480,1);
    load_settings();
    g_ui.zoom=6;
    g_set.single=layout;
    if (layout==2) {
        /* Legacy two-device single-deck multiplayer with library sharing:
         * topology stays 0, device A (role 0) is the implicit host, device B
         * (role 1) is the remote controller. This is the path that broke in
         * 1.5.8 when serve_cache() started reading per-client snapshots that
         * were never seeded outside the three-device host loop. */
        g_set.sharing=3;
        g_set.wifi_topology=0;
        g_set.role=g_touch?side:0;
    } else {
        g_set.wifi_topology=g_touch?side+2:1;
        configure_host_layout();
    }
    configure_host_layout();
    map_single=layout_single_deck();
    ui_apply_look(); mapping_load(g_data);
    library_setup(); library_open(g_music,g_cache,g_eng.rate);
    g_ui.browser=1;
    link_change(3,1);
    assert(link_active());
    int status=0, host_deck_b_loaded=0;
    if (!pid) controller(side);
    else {
        while(waitpid(pid,&status,WNOHANG)==0) {
            pump();
            if (layout==2 && g_eng.deck[1].track) host_deck_b_loaded=1;
        }
        if (layout==2) {
            /* The host must retain the loaded Deck B locally: its UI preview
             * cannot use peer_guide because the controller sends library rows
             * in that packet slot. */
            assert(host_deck_b_loaded || g_eng.deck[1].track);
            g_ui.browser=0;
            screenshot("host-deck-b.png");
        }
    }
    link_stop();
    library_close();
    engine_close();
    return status!=0;
}
