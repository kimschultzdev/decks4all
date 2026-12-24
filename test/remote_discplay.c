/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* A controller's browser shows the host's disc-play rows: the host sends
 * RL_DISCPLAY for a long track too big for its RAM, never for a short one,
 * and again when a change of the decoding window changes that. Host and
 * controller run in separate processes over loopback (250 MB free,
 * simulated: the 6-minute track fits next to 2:00 windows, not 2:45). */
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
    SDL_Delay(10);
}
#define WAIT_FOR(expr) do { \
    for (int tries=0;tries<600 && !(expr);tries++) pump(); \
    assert(expr); \
} while(0)

static const RemoteLibEntry *row(const char *name) {
    for (int i=0;i<link_remote_library_count();i++) {
        const RemoteLibEntry *e=link_remote_library_entry(i);
        if (e && !strcmp(e->rel,name)) return e;
    }
    return NULL;
}

static int flagged(const char *name) { const RemoteLibEntry *e=row(name); return e && (e->flags&RL_DISCPLAY); }

static void controller(void) {
    WAIT_FOR(link_connected() && row("long mix.mp3") && row("short.mp3"));
    fprintf(stderr,"remote rows (2:00 window): long mix flags 0x%x, short flags 0x%x\n",row("long mix.mp3")->flags,row("short.mp3")->flags);
    if (flagged("long mix.mp3")) { fprintf(stderr,"remote_discplay: long track flagged although it fits in RAM\n"); exit(1); }
    FILE *f=fopen("seen","w"); fclose(f);              /* the host raises its window now */
    for (int tries=0;tries<600 && !flagged("long mix.mp3");tries++) pump();
    fprintf(stderr,"remote rows (2:45 window): long mix flags 0x%x, short flags 0x%x\n",row("long mix.mp3")->flags,row("short.mp3")->flags);
    if (!flagged("long mix.mp3")) { fprintf(stderr,"remote_discplay: the long track is not flagged after the host raised its window\n"); exit(1); }
    if (flagged("short.mp3")) { fprintf(stderr,"remote_discplay: the short track is flagged for disc play\n"); exit(1); }
    fprintf(stderr,"remote_discplay: ok\n");
}

int main(void) {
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
    g_set.single=3;                                     /* a multiplayer layout, as in remote_touch.c */
    g_set.wifi_topology=g_touch?2:1;
    configure_host_layout();
    map_single=layout_single_deck();
    ui_apply_look(); mapping_load(g_data);
    library_setup(); library_open(g_music,g_cache,g_eng.rate);
    g_ui.browser=1;
    link_change(3,1);
    assert(link_active());
    int status=0;
    if (!pid) controller();
    else {
        int raised=0;
        while(waitpid(pid,&status,WNOHANG)==0) {
            pump();
            if (!raised && access("seen",F_OK)==0) {      /* the controller saw the rows: raise the window */
                raised=1; g_set.acache_window_s=165; acache_apply();
            }
        }
    }
    link_stop();
    library_close();
    engine_close();
    return status!=0;
}
