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
static unsigned head,cache_tail,folder,stamp[3],served[2],served_id[2];
static int total=-1;
static double updated[3];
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
    stamp[k]=0;
}
static void reset_cache(void) {
    for(int k=0;k<3;k++) {
        clear_view(k); loaded[k]=0;
        if(k<2) { served[k]=served_id[k]=0; lib_request_in[k]=-1; }
    }
    free(g_remote_lib); g_remote_lib=NULL;
    g_remote_lib_n=folder=0; total=queued=-1;
    remote_tab=0; requested_tab=-1;
    if (mail) SDL_LockMutex(mail);
    memset(browser_rows,0,sizeof browser_rows);
    if (mail) SDL_UnlockMutex(mail);
}
double remote_seconds(int k) {
    Deck *d=&remote_decks[k];
    double age=fmin(.12,fmax(0,now_seconds()-updated[k]));
    return d->pos/1000.+age*d->cur_speed;
}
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
    CachePacket p={htonl(CACHE_MAGIC),htonl(id),htonl(to->p[ID]),htonl(ROW),
                   htonl(library_revision),0,htonl(g_lib.n),0,htonl(to->p[SEQ]),{0}};
    unsigned row=q[1]==library_revision?q[2]:0;
    BrowserRow b={.marker=to->p[CTRL_INPUT+DUAL+6],.target=to->p[ID],
        .revision=library_revision,.index=row,.count=g_lib.n,.tab=g_ui.tab};
    if(!g_lib.n) transmit(&p,to,0);
    for(int i=0;i<6 && row<(unsigned)g_lib.n;i++,row++) {
        const LibEntry *e=&g_lib.e[row];
        RemoteLibEntry r={0};
        r.kind=htonl(e->kind);
        snprintf(r.title,sizeof r.title,"%.95s",e->title[0]?e->title:e->rel);
        snprintf(r.artist,sizeof r.artist,"%.95s",e->artist);
        snprintf(r.rel,sizeof r.rel,"%.255s",e->rel);
        if(e->kind==LIB_TRACK) {
            int key=key_resolve(e->key,e->key_det);
            r.bpm100=htonl(e->state==1&&e->bpm>0?(uint32_t)lround(e->bpm*100):0);
            r.key=htonl((uint32_t)(key<0?-1:key));
            r.dur=htonl(e->duration>0?(uint32_t)e->duration:0);
            r.flags=htonl((fav_is(e->path)?RL_FAV:0)|(e->stems?RL_STEMS:0)|(e->user_grid?RL_GRID:0)|
                          (e->damaged>0?RL_DAMAGED:0)|
                          (e->damaged<=0&&acache_is_discplay(e->fsize,e->duration>0?e->duration:e->est_dur)?RL_DISCPLAY:0)|   /* as the host's own browser shows it */
                          ((uint32_t)(library_played(e->path)&0xfff)<<8));
        } else {
            r.key=htonl(0xffffffffu);
            if (!strcmp(e->path,VROOT_NEW)) r.flags=htonl(RL_NEW);
        }
        if (!i) b.row=r;
        p.index=htonl(row); memcpy(p.bytes,&r,sizeof r); transmit(&p,to,sizeof r);
    }
    SDL_LockMutex(mail);
    browser_rows[owner]=b;
    SDL_UnlockMutex(mail);
    { unsigned ri=q[8]&0xFFFF, rd=(q[8]>>16)&1;
    if(q[1]==library_revision && q[7] && ri<(unsigned)g_lib.n &&
       (served_id[owner]!=to->p[ID] || (int32_t)(q[7]-served[owner])>0)) {
        served_id[owner]=to->p[ID]; served[owner]=q[7];
        request_revision[owner]=library_revision;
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
            engine_lock();
            v.pos=htonl(lround(d->pos*1000./t->rate));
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
static void accept_cache(CachePacket *p,double now) {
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
            if(queued>=0 && k==((queued>>16)&1) && v.title[0]) { g_ui.browser=0; queued=-1; }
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
        if(k==2) {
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
        if(k==2) g_ed.cues=d->cues;
        d->sync=!!(flags&2); d->keylock=!!(flags&4); d->loop_on=!!(flags&32);
        d->hpf_lock=!!(flags&128);
        if(k<2 && (layout_double_multiplayer() || k==assigned_deck_b())) {
            g_eng.pfl[layout_double_multiplayer()?k:0]=!!(flags&8);
            g_eng.quantize=!!(flags&16);
        }
        pos+=delay*d->cur_speed;
        if(fabs(prediction-pos)<.08) pos=.7*prediction+.3*pos;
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
    accept_cache(&row,now);
    if (folder==b.revision) remote_tab=b.tab;
}
static void drain_cache(double now) {
    for(int i=0;i<DEPTH;i++) {
        SDL_LockMutex(mail);
        if(head==cache_tail) { SDL_UnlockMutex(mail); break; }
        CachePacket p=incoming[cache_tail++%DEPTH];
        SDL_UnlockMutex(mail);
        if(linked) accept_cache(&p,now);
    }
}
