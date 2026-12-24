/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Two machines on one LAN: the disc-play rows reach a real controller.
 *   handheld:  device_discplay host <music folder>
 *   computer:  device_discplay controller
 * The host starts with its window from settings.conf (in OD2_DATA), serves its
 * library, and 15 s after a controller connects raises the window to the
 * largest this device allows. The controller checks that the rows it gets
 * carry the host's verdict before and after (long mixes: the host's own
 * acache_is_discplay; short tracks: never), and exits 0 when they do.
 * Run by hand; build it like test/remote_discplay.sh, without -DOD2_LOOPBACK_TEST. */
#define main decks4all_main
#include "../src/main.c"
#undef main
#include <assert.h>

static void pump(void) {
    continuous(.01f);
    link_tick(now_seconds());
    service_remote_library_request();
    apply_pending_cues();
    SDL_Delay(10);
}

static void setup(int controller, const char *music) {
    SDL_Init(0);
    g_desktop=1; g_touch=controller;
    screen_pick(844,390);
    setup_paths(music);
    engine_open(48000,480,1);
    load_settings();
    g_set.single=3;
    g_set.wifi_topology=controller?2:1;
    configure_host_layout();
    map_single=layout_single_deck();
    ui_apply_look(); mapping_load(g_data);
    library_setup(); library_open(g_music,g_cache,g_eng.rate);
    g_ui.browser=1;
    link_change(3,1);
    assert(link_active());
}

static void host_verdicts(const char *when) {
    fprintf(stderr,"host %s: window %d:%02d, %ld MB free\n",when,g_set.acache_window_s/60,g_set.acache_window_s%60,mem_available_mb());
    for (int i=0;i<g_lib.n;i++) {
        const LibEntry *e=&g_lib.e[i];
        double len=e->duration>0?e->duration:e->est_dur;
        fprintf(stderr,"  %-60.60s %6.1f MB %6.0f s  disc play: %s\n",e->path+strlen(g_music)+1,e->fsize/1e6,len,
                acache_is_discplay(e->fsize,len)?"YES":"no");
    }
}

static int host(void) {
    double t0=now_seconds(),connected=0,raised=0;
    for (int i=0;i<200 && g_lib.n<1;i++) pump();
    host_verdicts("at start");
    while (now_seconds()-t0<240) {
        pump();
        if (!connected && link_connected()) { connected=now_seconds(); fprintf(stderr,"host: controller connected after %.1f s\n",connected-t0); }
        if (connected && !raised && now_seconds()-connected>15) {
            raised=now_seconds();
            g_set.acache_window_s=acache_max_window();
            acache_apply();
            host_verdicts("raised to the largest window");
        }
        if (raised && now_seconds()-raised>30) break;
    }
    fprintf(stderr,"host: done (%s)\n",raised?"window raised":"no controller came");
    return !raised;
}

static const char *base(const char *p) { const char *s=strrchr(p,'/'); return s?s+1:p; }

/* the long mixes: tracks other than the short one (not the ".." row) */
static int is_long(const RemoteLibEntry *e) { return e && !strstr(e->rel,"short") && strcmp(base(e->rel),".."); }

static int controller(void) {
    double t0=now_seconds(),first=0;
    int n=0,bad=0,long_before=-1,long_after=-1;
    while (now_seconds()-t0<120 && !first) {
        pump();
        n=link_remote_library_count();
        if (link_connected() && n>=2) first=now_seconds();
    }
    if (!first) { fprintf(stderr,"controller: no rows from the host after 120 s (connected: %d)\n",link_connected()); return 1; }
    fprintf(stderr,"controller: connected, %d rows after %.1f s\n",n,first-t0);
    for (int i=0;i<n;i++) {
        const RemoteLibEntry *e=link_remote_library_entry(i);
        int d=!!(e->flags&RL_DISCPLAY);
        fprintf(stderr,"  before: %-60.60s flags 0x%02x  disc play: %s\n",base(e->rel),e->flags,d?"YES":"no");
        if (strstr(e->rel,"short")) bad|=d;
        else if (is_long(e)) long_before=long_before<0?d:(long_before&d);
    }
    /* the host raises its window 15 s after the link came up: wait for the long rows to turn */
    double until=now_seconds()+50;
    int last=-1;
    for (;;) {
        pump();
        int all=1,any=0,c=link_remote_library_count();
        if (c!=last) { fprintf(stderr,"  %.1f s: %d rows (connected %d)\n",now_seconds()-first,c,link_connected()); last=c; }
        for (int i=0;i<c;i++) {
            const RemoteLibEntry *e=link_remote_library_entry(i);
            if (is_long(e)) { all&=!!(e->flags&RL_DISCPLAY); any=1; }
        }
        if ((any && all) || now_seconds()>until) { long_after=any&&all; break; }
    }
    fprintf(stderr,"controller: after the host's raise (%.1f s after the first rows):\n",now_seconds()-first);
    for (int i=0;i<link_remote_library_count();i++) {
        const RemoteLibEntry *e=link_remote_library_entry(i);
        int d=!!(e->flags&RL_DISCPLAY);
        fprintf(stderr,"  after:  %-60.60s flags 0x%02x  disc play: %s\n",base(e->rel),e->flags,d?"YES":"no");
        if (strstr(e->rel,"short")) bad|=d;
    }
    int ok=long_before==0 && long_after==1 && !bad;
    fprintf(stderr,"device_discplay: %s (long rows before %d, after %d, short flagged %d)\n",ok?"ok":"FAIL",long_before,long_after,bad);
    return !ok;
}

int main(int argc,char **argv) {
    int ctl=argc>1 && !strcmp(argv[1],"controller");
    if (argc<2 || (!ctl && argc<3)) { fprintf(stderr,"usage: device_discplay host <music> | controller\n"); return 2; }
    setup(ctl,ctl?"empty":argv[2]);
    int r=ctl?controller():host();
    link_stop();
    library_close();
    engine_close();
    return r;
}
