/* UI-thread snapshots. The socket worker only queues datagrams, so the
 * host can replace its folder and release tracks safely between frames. */
enum { CACHE_MAGIC=0x44344334, ROW=1, STATE, PEAKS, CHUNK=320, DEPTH=128 };
typedef struct {
    uint32_t magic,source,target,type,revision,index,count,side,stamp;
    unsigned char bytes[CHUNK*NBANDS];
} CachePacket;
typedef struct {
    uint32_t pos,speed,bpm,first,gain,playing,cue,length;
    char title[256],artist[256],key[16];
    uint32_t detected,bar_phase,loop_beats,loop_start,loop_end,mask,hot[8],motion;
} View;
_Static_assert(sizeof(CachePacket)<sizeof(AudioPacket) && sizeof(CachePacket)!=4*WORDS,"cache packet size");
_Static_assert(sizeof(View)<=CHUNK*NBANDS && sizeof(RemoteLibEntry)<=CHUNK*NBANDS,"payload size");
static CachePacket incoming[DEPTH];
static double arrived[DEPTH];                      /* when the network thread got it */
static unsigned head,cache_tail,stamp[3],served[2],served_id[2];
static int total=-1;
static double updated[3];
/* The last state of each deck, for deck_follow(): the position as sent, when it
 * arrived, and how long after the packet it answers. */
static struct { int fresh; double pos,at,late; } sample[3];
static double sent_at[64];                         /* our last packets, by sequence */
static double usual;                               /* the time an answer needs when nothing holds it up */
/* A packet held up on its way says where the host was, not where it is. What
 * counts as held up depends on the network: on a slow one all are slow, and
 * `usual` gets there within a second. */
double link_answer_late(double rtt) {
    usual=usual>0?fmin(rtt,usual*1.03+.0005):rtt;
    return rtt<usual*1.5+.04?0:rtt;
}
/* the track last LOADed from here, as the host numbers it */
static struct { uint32_t host; unsigned track,serial; int deck; char rel[256]; } copy_of;
static Track mirrors[3];
Deck remote_decks[3];
static Track *observed[3];

/* The normal bulk transfer is supplemented by the first unacknowledged
 * row in each sync reply. This keeps the browser moving even when Wi-Fi
 * drops an entire burst of library packets. Old clients keep their guide. */
enum { BROWSER_MAGIC=0x44344237 };
typedef struct {
    uint32_t marker, target, revision, index, count, tab;
    RemoteLibEntry row;
} BrowserRow;
_Static_assert(sizeof(BrowserRow)<=(WORDS-GUIDE-1)*4 && CTRL_INPUT+DUAL+6<WORDS,"browser control payload");
static BrowserRow browser_rows[2];
static int remote_tab;

/* ---------- per-client library (host only) ---------- */
typedef struct {
    RemoteLibEntry *entries;
    char (*paths)[1024];
    int    count;
    unsigned revision;
    int    tab;
    char   root[1024];
    char   folder_dir[1024];   /* last physical folder (for FOLDERS tab) */
} ClientLib;
static ClientLib client_libs[2];
int link_remote_tab(void) { return remote_tab; }
static void add_browser_row(uint32_t *p,int owner) {
    SDL_LockMutex(mail);
    const BrowserRow *b=&browser_rows[owner];
    if (b->marker==BROWSER_MAGIC && b->target==p[ACK]) {
        p[GUIDE]=0;
        memcpy(p+GUIDE+1,b,sizeof *b);
    }
    SDL_UnlockMutex(mail);
}

int link_remote_total(void) { return total; }
static void clear_view(int k) {
    if(k==2 && g_ed.t==&mirrors[2]) { g_ed.t=NULL; g_ed.open=0; }
    free(mirrors[k].wave);
    mirrors[k]=(Track){0};
    remote_decks[k]=(Deck){0};
    stamp[k]=0; sample[k].fresh=0;
}
static void reset_cache(void) {
    for(int k=0;k<3;k++) {
        clear_view(k); loaded[k]=0;
        if(k<2) { served[k]=served_id[k]=0; lib_request_in[k]=-1; }
    }
    free(g_remote_lib); g_remote_lib=NULL;
    g_remote_lib_n=folder=0; total=queued=edit_seen=-1;
    remote_tab=0; requested_tab=-1;
    client_lib_clear_all();
    if (mail) SDL_LockMutex(mail);
    memset(browser_rows,0,sizeof browser_rows);
    if (mail) SDL_UnlockMutex(mail);
}
double remote_seconds(int k) {
    Deck *d=&remote_decks[k];
    double age=fmin(.12,fmax(0,now_seconds()-updated[k]));
    return d->pos/1000.+age*d->cur_speed;
}
int link_remote_sample(int k,double *seconds,double *late) {
    if (!linked || !sample[k].fresh) return 0;
    double age=now_seconds()-sample[k].at;
    sample[k].fresh=0;
    *seconds=sample[k].pos+age*remote_decks[k].cur_speed;
    *late=age<.25?sample[k].late:sample[k].late+age;
    return 1;
}
unsigned link_remote_copy_serial(void) { return copy_of.serial; }
int link_remote_copy_state(void) {
    if (!linked || !loaded[copy_of.deck]) return -1;
    return copy_of.serial && copy_of.host==peer && copy_of.track==loaded[copy_of.deck];
}
const char *link_remote_copy_rel(void) { return copy_of.rel; }
unsigned link_remote_copy_track(void) { return copy_of.track; }
void link_remote_edit_new(void) { edit_seen=-1; }
/* The host runs a packet's commands just after it answers it, so the first
 * answer may still show its deck without the edit. */
int link_remote_edit_answered(void) { return edit_seen>=2; }
void link_remote_edit(int command,double v) {
    if (edit_seen<0) { edit_seq=sequence+1; edit_seen=0; }
    link_remote_command(command | copy_of.deck<<8 | (copy_of.track&0x3fffff)<<9,(float)v);
}
void client_lib_navigate(int j, const char *path) {
    if (j < 0 || j > 1 || !path) return;
    ClientLib *cl = &client_libs[j];
    /* Copy the path up front: callers pass client_lib_path(j,i), which points
     * into cl->paths. Freeing cl->paths below would leave `path` dangling and
     * library_scan_remote would read freed memory (use-after-free). */
    char root_copy[1024];
    snprintf(root_copy, sizeof root_copy, "%s", path);
    RemoteLibEntry *entries = NULL; char (*paths)[1024] = NULL; int count = 0;
    library_scan_remote(root_copy, g_lib.cache, g_lib.rate, &entries, &paths, &count);
    if (mail) SDL_LockMutex(mail);                     /* link_remote_copy_path() reads the rows */
    RemoteLibEntry *old_entries = cl->entries; char (*old_paths)[1024] = cl->paths;
    cl->entries = entries; cl->paths = paths; cl->count = count;
    snprintf(cl->root, sizeof cl->root, "%s", root_copy);
    cl->revision++;
    if (mail) SDL_UnlockMutex(mail);
    free(old_entries); free(old_paths);
}
void client_lib_tab(int j, int tab) {
    if (j < 0 || j > 1 || tab < 0 || tab > 4) return;
    static const char *R[5] = { NULL, VROOT_FAV, VROOT_PLS, VROOT_PREP, VROOT_HIST };
    /* remember current physical folder before switching away */
    if (client_libs[j].tab == 0 && library_view_of(client_libs[j].root) == VIEW_FOLDER)
        snprintf(client_libs[j].folder_dir, sizeof client_libs[j].folder_dir,
                 "%s", client_libs[j].root);
    const char *root;
    if (tab == 0) root = client_libs[j].folder_dir[0] ? client_libs[j].folder_dir : od2_music_dir();
    else root = R[tab];
    client_libs[j].tab = tab;
    client_lib_navigate(j, root);
}
void client_lib_clear_all(void) {
    if (mail) SDL_LockMutex(mail);
    for (int j = 0; j < 2; j++) {
        free(client_libs[j].entries); free(client_libs[j].paths);
        memset(&client_libs[j], 0, sizeof client_libs[j]);
    }
    if (mail) SDL_UnlockMutex(mail);
}
/* The host's decoding window changed: which rows are disc play may have too.
 * Done from link_tick once the window has been still for a moment (a held
 * button steps it many times a second, and this looks at every file). */
static double discplay_due;
void client_lib_refresh_discplay(void) { discplay_due = now_seconds() + .3; }
static void client_lib_discplay_tick(double now) {
    if (discplay_due <= 0 || now < discplay_due) return;
    discplay_due = 0;
    for (int j = 0; j < 2; j++) {
        ClientLib *cl = &client_libs[j];
        int changed = 0;
        for (int i = 0; i < cl->count; i++) {
            RemoteLibEntry *r = &cl->entries[i];
            if (r->kind != LIB_TRACK || (r->flags & RL_DAMAGED)) continue;
            uint32_t f = (r->flags & ~(uint32_t)RL_DISCPLAY) | (library_row_discplay(cl->paths[i], (int)r->dur) ? RL_DISCPLAY : 0);
            if (f != r->flags) { r->flags = f; changed = 1; }
        }
        if (changed) cl->revision++;                    /* the controller fetches the rows again */
    }
}
int client_lib_count(int j)                       { return (j>=0&&j<2) ? client_libs[j].count : 0; }
unsigned client_lib_revision(int j)                { return (j>=0&&j<2) ? client_libs[j].revision : 0; }
const RemoteLibEntry *client_lib_entry(int j,int i){ return (j>=0&&j<2&&i>=0&&i<client_libs[j].count) ? &client_libs[j].entries[i] : NULL; }
const char *client_lib_path(int j,int i)           { return (j>=0&&j<2&&i>=0&&i<client_libs[j].count) ? client_libs[j].paths[i] : NULL; }

static void transmit(CachePacket *p,const Control *to,int n) {
#ifdef OD2_TEST_DROP_ROWS
    if (ntohl(p->type)==ROW) return;
#endif
    sendto(fd,(const char *)p,offsetof(CachePacket,bytes)+n,0,
           (const struct sockaddr *)&to->addr,sizeof to->addr);
}
/* Each controller acknowledges a contiguous prefix. Lost or reordered
 * chunks are retried on the next poll. Completed buffers cost no bandwidth. */
static void serve_cache(const Control *to,int owner) {
    const uint32_t *q=to->p+GUIDE+1;
    if(q[0]!=CACHE_MAGIC || to->p[ACK]!=id) return;
    ClientLib *cl = &client_libs[owner];
    CachePacket p={htonl(CACHE_MAGIC),htonl(id),htonl(to->p[ID]),htonl(ROW),
                   htonl(cl->revision),0,htonl(cl->count),0,htonl(to->p[SEQ]),{0}};
    unsigned row=q[1]==cl->revision?q[2]:0;
    BrowserRow b={.marker=to->p[CTRL_INPUT+DUAL+6],.target=to->p[ID],
        .revision=cl->revision,.index=row,.count=cl->count,.tab=cl->tab};
    if(!cl->count) transmit(&p,to,0);
    for(int i=0;i<6 && row<(unsigned)cl->count;i++,row++) {
        RemoteLibEntry r = cl->entries[row];
        /* convert host-order fields to network byte order for transmission */
        r.kind=htonl(r.kind); r.bpm100=htonl(r.bpm100);
        r.key=htonl(r.key); r.dur=htonl(r.dur); r.flags=htonl(r.flags);
        if (!i) b.row=r;
        p.index=htonl(row); memcpy(p.bytes,&r,sizeof r); transmit(&p,to,sizeof r);
    }
    SDL_LockMutex(mail);
    browser_rows[owner]=b;
    SDL_UnlockMutex(mail);
    { unsigned ri=q[8]&0xFFFF, rd=(q[8]>>16)&1;
    if(q[1]==cl->revision && q[7] && ri<(unsigned)cl->count &&
       (served_id[owner]!=to->p[ID] || (int32_t)(q[7]-served[owner])>0)) {
        served_id[owner]=to->p[ID]; served[owner]=q[7];
        request_revision[owner]=cl->revision;
        lib_request_in[owner]=ri; request_deck_in[owner]=rd;
    } }
    for(int k=0;k<3;k++) {
        if(k==2 && g_ed.open && owner!=grid_owner) continue;
        Deck grid={0};
        if(k==2 && g_ed.open && owner==grid_owner) {
            grid.track=g_ed.t; grid.id=2; grid.pos=g_eng.ed_pos;
            grid.playing=g_eng.ed_playing; grid.cur_speed=grid.playing?1:0;
            grid.cues=g_ed.cues;
        }
        Deck *d=k==2?&grid:&g_eng.deck[k];
        Track *t=d->track;
        if(t!=observed[k]) { observed[k]=t; identity[k]++; }
        int cols=t && t->wave?atomic_load(&t->wave_cols):0;
        if(cols>MAX_WAVE_COLS) cols=MAX_WAVE_COLS;
        p.side=htonl(k); p.type=htonl(STATE); p.revision=htonl(identity[k]);
        p.index=htonl(library_revision); p.count=htonl(cols);
        View v={0};
        if(t && t->rate>0) {
            double at=k<2?deck_display_pos(k,now_seconds()):d->pos;   /* d->pos moves a whole audio block at a time */
            engine_lock();
            v.pos=htonl(lround(fmax(0,at)*1000./t->rate));
            v.motion=htonl((int32_t)lround(d->cur_speed*1000000));
            v.speed=htonl(lround((1+d->tempo)*1000000));
            v.playing=htonl(!!d->playing | (!!d->sync<<1) | (!!d->keylock<<2) |
                (!!g_eng.pfl[k<2?k:0]<<3) | (!!g_eng.quantize<<4) |
                (!!d->loop_on<<5) | ((k==2 && g_ed.user_grid)<<6) |
                (!!d->hpf_lock<<7) | (k==2?(unsigned)g_eng.preview_route<<8:0));
            v.loop_beats=htonl(lround(d->loop_beats*1024));
            v.loop_start=htonl(lround(d->loop_start*1000./t->rate));
            v.loop_end=htonl(lround(d->loop_end*1000./t->rate));
            v.mask=htonl(d->cues.mask);
            for(int i=0;i<8;i++) v.hot[i]=htonl(lround(d->cues.hot[i]*1000));
            v.cue=htonl(lround(d->cue*1000./t->rate));
            engine_unlock();
            v.length=htonl(lround(fmax(deck_length(d),cols/WAVE_CPS)*1000));
            v.gain=htonl(lround(t->wave_gain*1000));
            if(atomic_load(&t->analysed)==1) {
                v.bpm=htonl(lround(t->bpm*1000)); v.first=htonl(lround(t->first_beat*1000));
                v.detected=htonl(t->key_det+1); v.bar_phase=htonl(t->bar_phase);
            }
            snprintf(v.title,sizeof v.title,"%s",t->title[0]?t->title:"Untitled");
            snprintf(v.artist,sizeof v.artist,"%s",t->artist);
            snprintf(v.key,sizeof v.key,"%.15s",t->key);
        }
        memcpy(p.bytes,&v,sizeof v); transmit(&p,to,sizeof v);
        p.type=htonl(PEAKS);
        unsigned at=(k==2 ? q[9] : q[3+2*k])==identity[k] ?
            (k==2 ? q[10] : q[4+2*k]) : 0;
        for(int j=0;j<(owner==k?7:3) && at<(unsigned)cols;j++) {
            unsigned n=cols-at; if(n>CHUNK)n=CHUNK;
            p.index=htonl(at); p.count=htonl(n);
            memcpy(p.bytes,t->wave+at*NBANDS,n*NBANDS);
            transmit(&p,to,n*NBANDS); at+=n;
        }
    }
}
static void accept_cache(CachePacket *p,double now,double at) {
    if(ntohl(p->source)!=peer || ntohl(p->target)!=id) return;
    unsigned rev=ntohl(p->revision),ix=ntohl(p->index),n=ntohl(p->count),k=ntohl(p->side);
    if(k>2) return;
    if(ntohl(p->type)==ROW) {
        if(n>65536 || (folder && (int32_t)(rev-folder)<0)) return;
        if(folder!=rev) {
            free(g_remote_lib); g_remote_lib=NULL; g_remote_lib_n=0;
            folder=rev; total=n; queued=-1; g_ui.sel=g_ui.scroll=0;
        }
        if(ix!=(unsigned)g_remote_lib_n || ix>=n) return;
        if(!(ix%64)) {
            RemoteLibEntry *rows=realloc(g_remote_lib,(ix+64)*sizeof *rows);
            if(!rows) return;
            g_remote_lib=rows;
        }
        RemoteLibEntry r; memcpy(&r,p->bytes,sizeof r); r.kind=ntohl(r.kind);
        r.bpm100=ntohl(r.bpm100); r.key=ntohl(r.key); r.dur=ntohl(r.dur); r.flags=ntohl(r.flags);
        r.title[95]=r.artist[95]=r.rel[255]=0;
        if(r.kind<0 || r.kind>LIB_UP) return;
        if(!r.title[0]) snprintf(r.title,sizeof r.title,"%.95s",r.rel[0]?r.rel:"Untitled");
        g_remote_lib[g_remote_lib_n++]=r;
        return;
    }
    Track *t=&mirrors[k]; Deck *d=&remote_decks[k];
    if(ntohl(p->type)==STATE) {
        unsigned seq=ntohl(p->stamp);
        if((int32_t)(seq-stamp[k])<=0 || n>MAX_WAVE_COLS) return;
        View v; memcpy(&v,p->bytes,sizeof v);
        if(rev!=loaded[k]) {
            clear_view(k); loaded[k]=rev;
            if(queued>=0 && k==((queued>>16)&1) && v.title[0]) {
                /* The host did load it (it refuses while the deck plays), so a
                 * copy for the headphones is of use. After a few seconds it is
                 * rather something the host's DJ loaded. */
                int i=queued&0xffff;
                if (layout_single_multiplayer() && i<g_remote_lib_n && g_remote_lib[i].kind==LIB_TRACK && now-queued_at<5) {
                    copy_of.host=peer; copy_of.track=rev; copy_of.deck=k; copy_of.serial++;
                    memcpy(copy_of.rel,g_remote_lib[i].rel,sizeof copy_of.rel);
                    remote_copy_request(&addr,role,i,folder,k);
                }
                g_ui.browser=0; queued=-1;
            }
        }
        stamp[k]=seq;
        if(!v.title[0]) return;
        if(!t->wave) {
            t->wave=malloc(MAX_WAVE_COLS*NBANDS);
            if(!t->wave) return;
            d->track=t; d->id=k; t->rate=1000; t->serial=track_next_serial();
            memcpy(t->title,v.title,sizeof v.title-1); memcpy(t->artist,v.artist,sizeof v.artist-1);
            memcpy(t->key,v.key,sizeof v.key-1);
        }
        t->total_frames=ntohl(v.length); t->decode_state=1;
        t->frames_ready=t->total_frames;
        t->wave_gain=fmin(16,fmax(.1,ntohl(v.gain)*.001));
        t->bpm=ntohl(v.bpm)*.001; t->first_beat=(int32_t)ntohl(v.first)*.001;
        t->key_det=(int)ntohl(v.detected)-1; t->analysed=t->bpm>0;
        t->bar_phase=(int)ntohl(v.bar_phase)&3;
        double prediction=remote_seconds(k),pos=ntohl(v.pos)*.001;
        d->tempo=fmin(3,fmax(.25,ntohl(v.speed)*.000001))-1;
        d->cur_speed=fmin(20,fmax(-20,(int32_t)ntohl(v.motion)*.000001));
        unsigned flags=ntohl(v.playing);
        if(k==2 && !editor_local_preview_active()) {
            g_ed.t=t; g_ed.open=1; g_ed.zoom=g_ed.zoom>0?g_ed.zoom:4;
            /* The host owns playback for this mirrored editor. Mark the
             * client view parked so editor_poll cannot snap it back to the
             * local default cue on every frame while packets arrive. */
            g_ed.parked=1;
            g_ed.user_grid=!!(flags&64);
            g_eng.preview_route=(flags>>8)&7;
            g_eng.ed_pos=pos*1000; g_eng.ed_playing=flags&1;
            g_ui.browser=0;
        }
        d->loop_beats=ntohl(v.loop_beats)/1024.f;
        d->loop_start=ntohl(v.loop_start); d->loop_end=ntohl(v.loop_end);
        d->cues.mask=ntohl(v.mask)&255;
        for(int i=0;i<8;i++) d->cues.hot[i]=ntohl(v.hot[i])*.001;
        if(k==2 && !editor_local_preview_active()) g_ed.cues=d->cues;
        d->sync=!!(flags&2); d->keylock=!!(flags&4); d->loop_on=!!(flags&32);
        d->hpf_lock=!!(flags&128);
        if(k<2 && (layout_double_multiplayer() || k==assigned_deck_b())) {
            g_eng.pfl[layout_double_multiplayer()?k:0]=!!(flags&8);
            g_eng.quantize=!!(flags&16);
        }
        pos+=delay*d->cur_speed;
        sample[k].pos=pos; sample[k].at=at; sample[k].fresh=1;
        sample[k].late=sequence-seq<64?link_answer_late(at-sent_at[seq%64]):9;
        if(fabs(prediction-pos)<.08) pos=.7*prediction+.3*pos;
        if(k==(unsigned)copy_of.deck && edit_seen>=0 && (int32_t)(seq-edit_seq)>=0) edit_seen++;
        /* The host takes a LOAD when the first packet with it arrives. Still
         * playing in the state after that one: it has refused. */
        if(queued>=0 && k==((queued>>16)&1) && (int32_t)(seq-queued_seq)>=0 && queued_seen++ && (flags&1)) {
            queued=-1; ui_toast("Pause Deck %c to load",'A'+k);
        }
        updated[k]=now; d->pos=pos*1000; d->playing=flags&1; d->cue=ntohl(v.cue);
    } else if(ntohl(p->type)==PEAKS && loaded[k]==rev && t->wave &&
              ix==(unsigned)atomic_load(&t->wave_cols) && n<=CHUNK && ix+n<=MAX_WAVE_COLS) {
        memcpy(t->wave+ix*NBANDS,p->bytes,n*NBANDS); t->wave_cols=ix+n;
    }
}
static void read_browser_row(const uint32_t *p,double now) {
    if (p[GUIDE] || p[GUIDE+1]!=BROWSER_MAGIC) return;
    BrowserRow b;
    memcpy(&b,p+GUIDE+1,sizeof b);
    if (b.target!=id || b.tab>=5 || b.index>b.count || b.count>65536) return;
    CachePacket row={htonl(CACHE_MAGIC),htonl(p[ID]),htonl(id),htonl(ROW),
                     htonl(b.revision),htonl(b.index),htonl(b.count),0,0,{0}};
    memcpy(row.bytes,&b.row,sizeof b.row);
    accept_cache(&row,now,now);
    if (folder==b.revision) remote_tab=b.tab;
}
static void drain_cache(double now) {
    for(int i=0;i<DEPTH;i++) {
        SDL_LockMutex(mail);
        if(head==cache_tail) { SDL_UnlockMutex(mail); break; }
        double at=arrived[cache_tail%DEPTH];
        CachePacket p=incoming[cache_tail++%DEPTH];
        SDL_UnlockMutex(mail);
        if(linked) accept_cache(&p,now,at);
    }
}
