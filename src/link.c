/* SPDX-License-Identifier: GPL-3.0-or-later
 * Two players on a trusted LAN. Physical slot zero is always local.
 * Channel identity, audio output and beat master are independent. */
#ifdef _WIN32
#include <winsock2.h>
typedef SOCKET Socket;
#define CLOSED INVALID_SOCKET
#elif defined(__SWITCH__)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int Socket;
#define CLOSED (-1)
#define closesocket close
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
typedef int Socket;
#define CLOSED (-1)
#define closesocket close
#endif
#include "od2.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifndef OD2_LINK_PORT
#define OD2_LINK_PORT 46820
#endif
enum { PORT=OD2_LINK_PORT, CHANNEL=5, CROSS=10, MASTER, PARAMS };
enum { MAGIC, SESSION, POLICY, AUDIO, RATE, FRAME, ROLE, ID, ACK, SEQ, SENT, ECHO, HELD,
       BPM, PHASE, PLAY, LEADER, TRACK, AGE, MIX, GUIDE=MIX+PARAMS*2, WORDS=GUIDE+1+GUIDE_BINS/4+12 };
/* Library controllers reuse the guide payload after its cache acknowledgements. */
enum { CTRL_INPUT=GUIDE+12, EVENTS=16, INPUT_MAGIC=0x44344931 };
/* Keep the legacy sample and button history in place. Dual controllers
 * append a marker, right stick and the two pairs of FX selections. */
enum { DUAL=5+EVENTS*2, DUAL_MAGIC=0x44344432 };
_Static_assert(CTRL_INPUT+DUAL+6<=WORDS,"dual controls fit");
enum { CONTROL_MAGIC=0x44344132, AUDIO_MAGIC=0x44344150, FRAMES=256, CAP=65536,
       MASK=CAP-1, SLOTS=CAP/FRAMES, QUEUE=256 };
typedef struct { uint32_t magic, source, target, frame; int16_t pcm[2*FRAMES]; } AudioPacket;
typedef struct { uint32_t p[WORDS], when; struct sockaddr_in addr; } Control;
typedef struct { uint32_t frame, generation; float data[2*FRAMES]; } Block;
typedef struct { atomic_uint read,write; Block slots[QUEUE]; } Queue;
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"Audio transport requires lock-free 32-bit indices");
_Static_assert(WORDS*4 < sizeof(AudioPacket),"control packet must fit receive buffer");
BeatGuide peer_guide;
static RemoteLibEntry *g_remote_lib;
int g_remote_lib_n;
static int lib_request_in[2] = {-1,-1};
static int request_deck, request_deck_in[2];
static int queued=-1;
static double queued_at;
static uint32_t sequence;                          /* of our last packet */
static uint32_t queued_seq; static int queued_seen;   /* the first packet with it, and states since */
static uint32_t edit_seq; static int edit_seen=-1;    /* the same for the last edit; -1 = not sent yet */
static unsigned queued_revision,request_revision[2];
static unsigned identity[3], loaded[3];
static int requested_tab=-1;
int link_take_tab_request(void) {
    int tab=requested_tab;
    requested_tab=-1;
    return tab;
}
/* UI thread only. Repeat recent edges so fast cue taps survive a missed poll.
 * Jog and FX are sampled independently and expire if the controller goes away. */
static uint32_t commands[EVENTS][2],command_sequence,received_command[2],sender[2],last_input_seq[2];
static struct sockaddr_in addr;
static int role;
static unsigned folder;
static int grid_owner=-1;
typedef struct { Uint32 at; float jog,fx[2]; unsigned types; } Stick;
/* Index by sender first so an idle controller cannot erase a live one. */
static Stick sticks[2][2];
static int fx_override[2][2];
void link_remote_command(int command, float argument) {
    if (!remote_library_client() || !link_connected() || command<=0) return;
    uint32_t *event=commands[command_sequence++%EVENTS];
    event[0]=command; memcpy(event+1,&argument,sizeof argument);
}
void link_remote_seek(int side, double seconds) {
    /* Keep the track generation on each repeated command. A late packet
     * from an old drag must not seek a replacement track. */
    unsigned tag=loaded[side]&0x3fffff;
    link_remote_command(LINK_CMD_SEEK | (side<<8) | (tag<<9),(float)seconds);
}
void link_sticks(int k,float *jog,float fx[2]) {
    /* Restore local choices after the release ramp or on local takeover.
     * Remote selections never enter settings.conf. */
    for(int i=0;i<2;i++) if(fx_override[k][i] && (fx[i] || !g_eng.deck[k].fx_amt[i])) {
        g_eng.fx_type[k][i]=g_set.fx[k][i];
        fx_override[k][i]=0;
    }
    if (!sender[0] && !sender[1]) return;
    Uint32 now=SDL_GetTicks();
    for(int j=0;j<2;j++) {
        int owner=j? k : !k; /* assigned controller wins simultaneous moves */
        const Stick *s=&sticks[owner][k];
        if(!sender[owner] || now-s->at>180) continue;
        if(s->jog) *jog=s->jog;
        for(int i=0;i<2;i++) if(s->fx[i]) {
            fx[i]=s->fx[i];
            unsigned type=(s->types>>(8*i))&255;
            if(type && type<=NFX) {
                int t=(int)type-1;
                if(g_eng.fx_type[k][i]!=t) g_eng.fx_type[k][i]=t;
                fx_override[k][i]=1;
            }
        }
    }
}
static void encode_stick(uint32_t *p,const Deck *d) {
    p[0]=(int32_t)lroundf(32767*d->jog);
    for(int i=0;i<2;i++) p[i+1]=lroundf(32767*d->fx_amt[i]);
}
static void decode_stick(Stick *s,const uint32_t *p,unsigned types) {
    s->at=SDL_GetTicks();
    s->jog=fminf(1,fmaxf(-1,(int32_t)p[0]/32767.f));
    for(int i=0;i<2;i++) s->fx[i]=fminf(1,p[1+i]/32767.f);
    s->types=types;
}
static void receive_controls(const uint32_t *packet,int k) {
    const uint32_t *p=packet+CTRL_INPUT;
    if(p[0]!=INPUT_MAGIC) return;
    if(sender[k]!=packet[ID]) {
        sender[k]=packet[ID]; received_command[k]=last_input_seq[k]=0;
    }
    if((int32_t)(packet[SEQ]-last_input_seq[k])<=0) return;
    last_input_seq[k]=packet[SEQ];
    int dual=p[DUAL]==DUAL_MAGIC;
    if(dual) {
        decode_stick(&sticks[k][0],p+1,p[DUAL+4]);
        decode_stick(&sticks[k][1],p+DUAL+1,p[DUAL+5]);
    } else {
        sticks[k][!k]=(Stick){0};
        decode_stick(&sticks[k][k],p+1,0);
    }
    Deck *d=&g_eng.deck[k];
    uint32_t end=p[4],n=end-received_command[k];
    if(n>EVENTS) n=EVENTS;
    for(;n;n--) {
        const uint32_t *event=p+5+2*((end-n)%EVENTS);
        float v; memcpy(&v,event+1,sizeof v);
        if(!isfinite(v)) continue;
        uint32_t cmd=event[0];
        /* Bit 8: double-deck multiplayer client targets deck B */
        if(cmd&0x100) { d=&g_eng.deck[1]; cmd&=~0x100u; } else d=&g_eng.deck[dual?0:k];
        if ((cmd&255)==LINK_CMD_SEEK) {
            int side=d==&g_eng.deck[1];
            if (d->track && !d->playing && (cmd>>9)==(identity[side]&0x3fffff) &&
                v>=0 && v<=deck_length(d)+.001)
                deck_seek_seconds(d,fmin(v,fmax(0,deck_length(d)-1.0/d->track->rate)));
            continue;
        }
        if ((cmd&255)>=LINK_CMD_EDIT_BPM && (cmd&255)<LINK_CMD_EDIT_HOT+8) {
            /* The two halves of a grid belong together only when they come from
             * the same client for the same track, one after the other. */
            static struct { uint32_t track; float bpm; } half[2];
            uint32_t track=cmd>>9; int what=cmd&255, side=d==&g_eng.deck[1];
            float bpm=half[k].track==track?half[k].bpm:0;
            half[k].bpm=0;
            if (!d->track || track!=(identity[side]&0x3fffff)) continue;
            if (what==LINK_CMD_EDIT_BPM) { half[k].track=track; half[k].bpm=v; }
            else if (what==LINK_CMD_EDIT_FIRST) { if (bpm>=40 && bpm<=300 && v>=0 && v<=240/bpm+.001f) editor_client_grid(d,bpm,v); }
            else if (v<3000 && v<=deck_length(d)) editor_client_hotcue(d,what-LINK_CMD_EDIT_HOT,v);
            continue;
        }
        switch(cmd) {
        case LINK_CMD_TAB:
            if (v>=0 && v<5 && (int)v==v) client_lib_tab(k,(int)v);
            break;
        case LINK_CMD_PLAY: deck_play(d); break;
        case LINK_CMD_CUE_DOWN: deck_cue_down(d); break;
        case LINK_CMD_CUE_UP: deck_cue_up(d); break;
        case LINK_CMD_JUMP: if(fabsf(v)<=128) deck_beat_jump(d,v); break;
        case LINK_CMD_SYNC: deck_sync_toggle(d); break;
        case LINK_CMD_RESET: deck_tempo_reset(d); break;
        case LINK_CMD_TEMPO: if(fabsf(v)<=.1f) deck_tempo_nudge(d,v); break;
        case LINK_CMD_MT: deck_keylock_toggle(d); break;
        case LINK_CMD_HPF: deck_hpf_toggle(d); break;
        case LINK_CMD_PFL: { int dk=d==&g_eng.deck[1]?1:0; g_eng.pfl[dk]=!g_eng.pfl[dk]; } break;
        case LINK_CMD_HOT: if(v>=0 && v<8) deck_hot(d,(int)v); break;
        case LINK_CMD_SCALE: if(v==.5f || v==2) deck_loop_scale(d,v); break;
        case LINK_CMD_LOOP: deck_loop_toggle(d); break;
        case LINK_CMD_QUANTIZE: g_set.quantize=g_eng.quantize=!g_eng.quantize; break;
        case LINK_CMD_GRID_OPEN:
            if(v>=0 && (int)v<client_lib_count(k) && (int)v==v) {
                const RemoteLibEntry *re = client_lib_entry(k,(int)v);
                if (re && re->kind==LIB_TRACK) {
                    if(g_ed.open) { editor_close(); g_ed.remote=0; }
                    grid_owner=-1;
                    remote_grid_open(client_lib_path(k,(int)v));
                    if (g_ed.open && g_ed.t) grid_owner=k;
                }
            }
            break;
        case LINK_CMD_GRID_BUTTON:
            if(grid_owner==k && v>=0 && v<2048) remote_grid_button((int)v);
            break;
        case LINK_CMD_GRID_CLOSE:
            if(grid_owner==k && g_ed.open) { editor_close(); g_ed.remote=0; grid_owner=-1; }
            break;
        case LINK_CMD_GRID_SEEK:
            if(grid_owner==k && g_ed.open && fabsf(v)<3000) editor_seek(v);
            break;
        case LINK_CMD_GRID_HOT_SET:
            if(grid_owner==k && g_ed.open && v>=0 && v<8) editor_hotcue((int)v);
            break;
        case LINK_CMD_GRID_HOT_DELETE:
            if(grid_owner==k && g_ed.open && v>=0 && v<8) editor_hotcue_delete((int)v);
            break;
        }
    }
    received_command[k]=end;
}
int link_remote_library_count(void) { return g_remote_lib_n; }
const RemoteLibEntry *link_remote_library_entry(int i) { return i >= 0 && i < g_remote_lib_n ? &g_remote_lib[i] : NULL; }
void link_remote_library_request(int i, int deck) {
    if (i >= 0 && i < g_remote_lib_n) {
        queued=i | (deck ? 0x10000 : 0); queued_revision++; queued_at=now_seconds();
        queued_seq=sequence+1; queued_seen=0;
    }
}
static int request_client_slot = -1;
int link_remote_library_take_request(void) {
    for (int j=0;j<2;j++) {
        int i=lib_request_in[j]; lib_request_in[j]=-1;
        if (i < 0) continue;
        /* Reject stale requests: the client may have navigated to a new
         * folder between the serve_cache that stored this request and now.
         * The old index would point into the wrong library. */
        if(request_revision[j]!=client_lib_revision(j)) continue;
        request_deck=request_deck_in[j]; request_client_slot=j; return i;
    }
    request_client_slot = -1;
    return -1;
}
int link_remote_library_request_deck(void) { return request_deck; }
int link_remote_library_request_client(void) { return request_client_slot; }
static Queue rx,tx;
static Block *reserve(Queue *q) {
    unsigned w=atomic_load_explicit(&q->write,memory_order_relaxed);
    return w-atomic_load_explicit(&q->read,memory_order_acquire)<QUEUE ? q->slots+w%QUEUE : NULL;
}
static void publish(Queue *q) { atomic_fetch_add_explicit(&q->write,1,memory_order_release); }
static Block *peek(Queue *q) {
    unsigned r=atomic_load_explicit(&q->read,memory_order_relaxed);
    return r==atomic_load_explicit(&q->write,memory_order_acquire) ? NULL : q->slots+r%QUEUE;
}
static void consume(Queue *q) { atomic_fetch_add_explicit(&q->read,1,memory_order_release); }

static Socket fd=CLOSED;
static SDL_Thread *worker;
static SDL_mutex *mail;
static atomic_int quit;
static atomic_uint clock_frame, stream, gaps, overflows;
static Control inbox,outbox,host_in[2];

/* Only the network thread accesses these endpoints. Each controller needs
 * its own acknowledgement and timing echo, even on the same LAN address. */
static Control clients[2];
static double client_seen[2];
static unsigned client_mask;

/* Keep v2 control and PCM packets unchanged. After pairing, send a small
 * RGB565 thumbnail in six independent, reorderable datagrams. A second pass
 * repairs loss and a slow refresh allows a late or reconnecting player to join. */
enum { ART_MAGIC=0x44344143, PARTS=6, PIXELS=COVER_SIDE*COVER_SIDE/PARTS };
typedef struct {
    uint32_t magic,source,target,track,part;
    char title[96],artist[96],key[16];
    uint16_t pixels[PIXELS];
} ArtPacket;
_Static_assert(sizeof(ArtPacket)<sizeof(AudioPacket) && sizeof(ArtPacket)!=WORDS*4,"art datagram size");
static ArtPacket art_out,art_in[PARTS];
static unsigned art_pending,art_mask,art_track,art_sent;
static double art_next;
static CoverArt assembled;

static void collect_art(unsigned source,unsigned serial) {
    SDL_LockMutex(mail);
    for (unsigned i=0;i<PARTS;i++) if (art_pending&(1u<<i)) {
        const ArtPacket *a=art_in+i;
        if (ntohl(a->source)!=source || ntohl(a->track)!=serial) continue;
        memcpy(peer_guide.title,a->title,sizeof a->title-1);
        memcpy(peer_guide.artist,a->artist,sizeof a->artist-1);
        memcpy(peer_guide.key,a->key,sizeof a->key-1);
        if (ntohl(a->part)<PARTS && !peer_guide.cover.valid) {
            for (int j=0;j<PIXELS;j++) assembled.pixels[i*PIXELS+j]=ntohs(a->pixels[j]);
            art_mask|=1u<<i;
            if (art_mask==(1u<<PARTS)-1) { assembled.valid=1; peer_guide.cover=assembled; }
        }
    }
    art_pending=0;
    SDL_UnlockMutex(mail);
}
static unsigned destination;
static uint32_t id, peer, received, echo, arrival, generation, leader;
static uint32_t version[PARAMS], cached[PARAMS];
static double next_send,last_seen,delay,first_seen;
static atomic_int linked;
static int previous_play,other_play,rate,external;
static unsigned track_serial,peer_track,local_track;
static Track *last_track;

static int wireless,session,sharing;
static uint32_t discovery_ip; /* IPv4 in network byte order, fixed until link_stop */
static const int sharing_order[4]={3,0,1,2};
static int three_instance(void) { return sharing==3 && g_set.wifi_topology>0; }
static int host_instance(void) { return three_instance() && g_set.wifi_topology==1; }
#if defined(__APPLE__) && !defined(OD2_LOOPBACK_TEST)
#define OD2_BONJOUR
#include "link_bonjour.inc"
#endif
static void send_link(const void *buf, int n, const struct sockaddr_in *peer_addr) {
    if (host_instance()) {
        for (int i=0;i<2;i++) {
            Control *c=&clients[i];
            if (c->p[ID] && SDL_GetTicks()-c->when<1500)
                sendto(fd,(const char *)buf,n,0,(struct sockaddr *)&c->addr,sizeof c->addr);
        }
    } else sendto(fd,(const char *)buf,n,0,(const struct sockaddr *)peer_addr,sizeof *peer_addr);
}
int link_active(void) { return fd!=CLOSED; }
int link_connected(void) { return linked; }
int link_master(void) {
    if (host_instance()) return linked;
    return linked && !external && (leader&1)==(unsigned)(role&1);
}
int link_external(void) { return linked && external; }

/* Only the callback touches the delay line, sample cursor and timestamp map.
 * A stale or duplicated datagram can never overwrite a different generation.
 * The read head steers continuously instead of shifting each packet in isolation. */
static Block jitter[SLOTS];
static float local_pcm[2*CAP];
static uint32_t cursor,head,latest;
static unsigned current;
static int primed,locked;
static double fraction,correction;
static float gain,tail[2];
static void drain(unsigned gen,int latency) {
    for (int left=0;left<8;left++) {
        Block *b=peek(&rx);
        if (!b) break;
        if (b->generation==gen) {
            uint32_t end=b->frame+FRAMES;
            if (!locked || (int32_t)(end-latest)>0) latest=end;
            if (!locked || (int32_t)(latest-head)>latency*2 || (int32_t)(latest-head)<-latency) {
                head=latest-latency; fraction=correction=0; gain=0; locked=1;
            }
            int32_t ahead=(int32_t)(b->frame-head);
            if (ahead> -FRAMES && ahead<CAP-FRAMES) jitter[(b->frame/FRAMES)%SLOTS]=*b;
        }
        consume(&rx);
    }
}
static const float *sample_at(uint32_t frame) {
    Block *b=&jitter[(frame/FRAMES)%SLOTS];
    return b->generation==current && b->frame==(frame&~(FRAMES-1u)) ?
        b->data+2*(frame%FRAMES) : NULL;
}
void link_audio(float *pcm,int n) {
    unsigned gen=atomic_load_explicit(&stream,memory_order_acquire);
    if (!gen) return;
    if (current!=gen) {
        current=gen; cursor=0; primed=locked=0; fraction=correction=0; gain=0;
    }
    if (role) {
        while (n) {
            unsigned at=cursor%FRAMES;
            int count=FRAMES-at; if (count>n) count=n;
            Block *b=reserve(&tx);
            /* Assemble locally so a queue recovering mid-packet never publishes partial audio. */
            memcpy(local_pcm+2*at,pcm,2*count*sizeof(float));
            cursor+=count; pcm+=2*count; n-=count;
            if (cursor%FRAMES==0) {
                if (b) {
                    b->generation=gen; b->frame=cursor-FRAMES;
                    memcpy(b->data,local_pcm,sizeof b->data); publish(&tx);
                } else atomic_fetch_add(&overflows,1);
            }
        }
    } else {
        int latency=rate/4;
        drain(gen,latency);
        if (locked) {
            /* Slow PLL averages callback granularity and WiFi bursts. */
            double err=(int32_t)(latest-head)-latency;
            double target=fmax(-.004,fmin(.004,err/(rate*2.)));
            correction+=(target-correction)*n/(rate*.6);
        }
        for (int i=0;i<n;i++,cursor++) {
            int dst=2*(cursor&MASK),src=2*((cursor-latency)&MASK);
            int ready=primed>=latency; if (!ready) primed++;
            const float *a=locked?sample_at(head):NULL,*b=a?sample_at(head+1):NULL;
            if (!a && gain==1) atomic_fetch_add(&gaps,1);
            gain=a?fminf(1,gain+1.f/64):fmaxf(0,gain-1.f/64);
            for (int c=0;c<2;c++) {
                local_pcm[dst+c]=pcm[2*i+c];
                if (a) tail[c]=a[c]+(b?fraction*(b[c]-a[c]):0);
                pcm[2*i+c]=(ready?local_pcm[src+c]:0)+gain*tail[c];
            }
            if (locked) {
                fraction+=1+correction;
                unsigned step=(unsigned)fraction;
                head+=step; fraction-=step;
            }
        }
    }
    atomic_store(&clock_frame,cursor);
}

/* Worker owns socket I/O, codec conversion and delayed duplicate packets.
 * mail protects small UI control snapshots only. Never taken by the callback. */
static void send_audio(const Control *to,unsigned gen) {
    static AudioPacket recovery[8];
    static unsigned saved,count;
    if (saved!=gen) { saved=gen;count=0; }
    for (int i=0;i<16;i++) {
        Block *b=peek(&tx);
        if (!b) break;
        if (!gen || b->generation!=gen) { consume(&tx); continue; }
        AudioPacket packet={htonl(AUDIO_MAGIC),htonl(id),htonl(to->p[ACK]),htonl(b->frame),{0}};
        for (int j=0;j<2*FRAMES;j++)
            packet.pcm[j]=(int16_t)htons((uint16_t)(int16_t)(32767*fminf(1,fmaxf(-1,b->data[j]))));
        consume(&tx);
#ifdef OD2_FAULT_TEST
        if (count%29<4) SDL_Delay(5);
        if (count%13!=0)
#endif
        sendto(fd,(const char *)&packet,sizeof packet,0,(const struct sockaddr *)&to->addr,sizeof to->addr);
        if (count>=8)
            sendto(fd,(const char *)&recovery[count%8],sizeof packet,0,(const struct sockaddr *)&to->addr,sizeof to->addr);
        recovery[count%8]=packet; count++;
    }
}

int link_decode_beat(const unsigned char *p,int n,int player,double *bpm) {
    if (n!=96 || memcmp(p,"Qspt1WmJOL",10) || p[10]!=0x28 || p[31]!=1 || p[32] ||
        p[33]!=player || p[34] || p[35]!=60 || p[92]<1 || p[92]>4) return 0;
    uint32_t pitch; memcpy(&pitch,p+84,4); pitch=ntohl(pitch);
    unsigned raw=p[90]*256+p[91];
    if (!pitch || pitch>0x200000 || raw==65535) return 0;
    *bpm=raw*(double)pitch/104857600.;
    return *bpm>=20 && *bpm<=400;
}

#include "link_cache.inc"

/* Called by the copy server's thread; client_lib_navigate() may replace the
 * rows at the same time, so the path is copied out under the lock. */
int link_remote_copy_path(int slot,int index,unsigned revision,char *out,size_t n) {
    int j=three_instance() ? slot-1 : slot, ok=0;
    SDL_LockMutex(mail);
    const RemoteLibEntry *e=client_lib_entry(j,index);
    if (e && e->kind==LIB_TRACK && (!revision || revision==client_lib_revision(j))) {
        snprintf(out,n,"%s",client_lib_path(j,index)); ok=1;
    }
    SDL_UnlockMutex(mail);
    return ok;
}

static int SDLCALL network(void *unused) {
    (void)unused;
    Control to={0};
    ArtPacket art={0};
    unsigned gen=0;
#ifdef OD2_BONJOUR
    Bonjour bonjour={0};
    const int automatic=!external && (!discovery_ip || discovery_ip==htonl(INADDR_BROADCAST));
#endif
    while (!atomic_load(&quit)) {
#ifdef OD2_BONJOUR
        if (automatic) bonjour_tick(&bonjour);
#endif
        SDL_LockMutex(mail);
        if (outbox.p[ID]) { to=outbox; outbox.p[ID]=0; gen=destination; art=art_out; }
        SDL_UnlockMutex(mail);
        if (to.p[ID]) {
            uint32_t p[WORDS],ms=SDL_GetTicks();
            if (host_instance()) {
                for (int i=0;i<2;i++) {
                    Control *c=&clients[i];
                    if (!c->p[ID] || ms-c->when>=1500) continue;
                    memcpy(p,to.p,sizeof p);
                    p[SENT]=ms; p[FRAME]=atomic_load(&clock_frame);
                    p[AGE]=ms-to.when;
                    /* p is still in host byte order. The single conversion
                     * below must encode these fields exactly once. */
                    p[ACK]=c->p[ID];
                    p[ECHO]=c->p[SENT];
                    p[HELD]=ms-c->when;
                    add_browser_row(p,i);
                    for (int j=0;j<WORDS;j++) p[j]=htonl(p[j]);
                    sendto(fd,(const char *)p,sizeof p,0,(struct sockaddr *)&c->addr,sizeof c->addr);

                }
            } else {
#ifdef OD2_BONJOUR
                if (!to.p[ACK] && bonjour.ip) to.addr.sin_addr.s_addr=bonjour.ip;
#endif
                memcpy(p,to.p,sizeof p);
                p[SENT]=ms; p[FRAME]=atomic_load(&clock_frame); p[AGE]=ms-to.when;
                if (p[ECHO]) p[HELD]=ms-p[HELD];
                if (sharing==3 && !role) add_browser_row(p,1);
                for (int i=0;i<WORDS;i++) p[i]=htonl(p[i]);
                if (to.addr.sin_addr.s_addr) send_link(p,sizeof p,&to.addr);
            }
            if (art.magic)
                send_link(&art,sizeof art,&to.addr);
            to.p[ID]=0;
        }
        if (role && wireless && !external) send_audio(&to,gen);
        for (int i=0;i<96;i++) {
            union { AudioPacket a; ArtPacket art; uint32_t p[WORDS]; unsigned char raw[sizeof(AudioPacket)+1]; } pkt;
            struct sockaddr_in from={0};
#ifdef _WIN32
            int len=sizeof from;
#else
            socklen_t len=sizeof from;
#endif
            int n=recvfrom(fd,(char *)&pkt,sizeof pkt,0,(struct sockaddr *)&from,&len);
            if (n<0) break;
            unsigned ms=SDL_GetTicks();
            if (external) {
                double bpm;
                if (!link_decode_beat(pkt.raw,n,external,&bpm)) continue;
                SDL_LockMutex(mail);
                inbox.addr=from; inbox.when=ms; inbox.p[BPM]=(uint32_t)lround(bpm*1000);
                inbox.p[PLAY]=1; inbox.p[ID]=1;
                SDL_UnlockMutex(mail);
                continue;
            }
            if (host_instance()) {
                if (from.sin_port!=htons(PORT+1) && from.sin_port!=htons(PORT+2)) continue;
            } else if (from.sin_port!=htons(PORT+!role) ||
                       (discovery_ip && discovery_ip!=htonl(INADDR_BROADCAST) &&
                        from.sin_addr.s_addr!=discovery_ip)) continue;
            if(sharing==3 && role && n>=(int)offsetof(CachePacket,bytes) &&
               n<=(int)sizeof(CachePacket) && ntohl(pkt.p[0])==CACHE_MAGIC) {
                CachePacket cp={0}; memcpy(&cp,&pkt,n);
                int len=n-(int)offsetof(CachePacket,bytes);
                if (ntohl(cp.type)==ROW && ntohl(cp.count)) {
                    /* 1.5.2 rows end after kind. cp is zero-filled, but
                     * a missing musical key is encoded as -1, not C. */
                    if (len==offsetof(RemoteLibEntry,bpm100))
                        memset(cp.bytes+offsetof(RemoteLibEntry,key),0xff,sizeof(uint32_t));
                    else if (len!=sizeof(RemoteLibEntry)) continue;
                }
                /* accept_cache checks the sender on the UI thread, which
                 * owns peer and can finish the handshake in the same tick. */
                if(ntohl(cp.target)!=id ||
                   (ntohl(cp.type)==STATE && len!=sizeof(View)) ||
                   (ntohl(cp.type)==PEAKS && len!=NBANDS*ntohl(cp.count))) continue;
                SDL_LockMutex(mail);
                if(head-cache_tail<DEPTH) { arrived[head%DEPTH]=now_seconds(); incoming[head++%DEPTH]=cp; }
                SDL_UnlockMutex(mail);
                continue;
            }
            if (n==sizeof(ArtPacket)) {
                unsigned part=ntohl(pkt.art.part);
                if (!to.p[ACK] || from.sin_addr.s_addr!=to.addr.sin_addr.s_addr ||
                    ntohl(pkt.art.magic)!=ART_MAGIC || ntohl(pkt.art.source)!=to.p[ACK] ||
                    (ntohl(pkt.art.target)!=0 && ntohl(pkt.art.target)!=id) || part>PARTS) continue;
                if (part==PARTS) part=0; /* text only */
                SDL_LockMutex(mail);
                art_in[part]=pkt.art; art_pending|=1u<<part;
                SDL_UnlockMutex(mail);
                continue;
            }
            if (n==sizeof(AudioPacket)) {
                if (!gen || role || from.sin_addr.s_addr!=to.addr.sin_addr.s_addr ||
                    ntohl(pkt.a.source)!=to.p[ACK] || ntohl(pkt.a.target)!=id ||
                    ntohl(pkt.a.magic)!=AUDIO_MAGIC || ntohl(pkt.a.frame)%FRAMES) continue;
                Block *b=reserve(&rx);
                if (!b) { atomic_fetch_add(&overflows,1); continue; }
                b->frame=ntohl(pkt.a.frame); b->generation=gen;
                for (int j=0;j<2*FRAMES;j++) b->data[j]=(int16_t)ntohs((uint16_t)pkt.a.pcm[j])/32768.f;
                publish(&rx);
                continue;
            }
            if (n!=4*WORDS) continue;
            uint32_t *p=pkt.p;
            for (int j=0;j<WORDS;j++) p[j]=ntohl(p[j]);
            if (p[MAGIC]!=CONTROL_MAGIC || p[POLICY]!=sharing || p[SESSION]!=session ||
                (host_instance() ? (p[ROLE]<1 || p[ROLE]>2 || from.sin_port!=htons(PORT+p[ROLE]))
                                 : p[ROLE]!=(three_instance()?0:!role)) || p[AUDIO]!=wireless ||
                (wireless && p[RATE]!=rate) ||
                !p[ID] || (p[ACK] && p[ACK]!=id) || p[BPM]>500000 || p[PLAY]>1 ||
                p[PHASE]>=1000000 || p[AGE]>500 || (!host_instance() && to.p[ACK] &&
                (p[ID]!=to.p[ACK] || from.sin_addr.s_addr!=to.addr.sin_addr.s_addr))) continue;
            Control *dest=&inbox;
            if (host_instance()) {
                int index=p[ROLE]-1;
                Control *c=&clients[index];
                if (c->p[ID] && ms-c->when<1500 &&
                    (c->p[ID]!=p[ID] || c->addr.sin_addr.s_addr!=from.sin_addr.s_addr ||
                     (int32_t)(p[SEQ]-c->p[SEQ])<=0)) continue;
                memcpy(c->p,p,sizeof c->p); c->addr=from; c->when=ms;
                dest=&host_in[index];
            }
            SDL_LockMutex(mail);
            if (host_instance() || !dest->p[ID] || (int32_t)(p[SEQ]-dest->p[SEQ])>0) {
                memcpy(dest->p,p,sizeof dest->p); dest->addr=from; dest->when=ms;
            }
            SDL_UnlockMutex(mail);
        }
        /* select() instead of busy-wait: wakes immediately on incoming data,
         * saves CPU on the A35 when idle or between packets. */
        {
#ifdef _WIN32
            fd_set rset; FD_ZERO(&rset); FD_SET(fd, &rset);
            struct timeval tv = {0, (wireless && !external) ? 1000 : 3000};
            select(0, &rset, NULL, NULL, &tv);
#else
            fd_set rset; FD_ZERO(&rset); FD_SET(fd, &rset);
            struct timeval tv = {0, (wireless && !external) ? 1000 : 3000};
            select(fd + 1, &rset, NULL, NULL, &tv);
#endif
        }
    }
#ifdef OD2_BONJOUR
    bonjour_close(&bonjour);
#endif
    return 0;
}

static void forget(void) {
    reset_cache();
    atomic_store(&stream,0);
    engine_lock();
    g_eng.peer_bpm=0; g_eng.peer_playing=0;
    g_eng.deck[0].sync=0; g_eng.deck[0].pll=1;
    engine_unlock();
    peer_guide=(BeatGuide){0}; art_mask=art_sent=0; art_next=0;
    linked=0; peer=received=echo=leader=0; delay=0; next_send=0;
    previous_play=other_play=peer_track=0;
    /* Never replay the previous host's commands after rediscovery. */
    memset(commands,0,sizeof commands);
    memset(sender,0,sizeof sender); grid_owner=-1;
}
void link_stop(void) {
    remote_copy_stop();
    if (!link_active()) return;
    atomic_store(&quit,1);
    if (worker) SDL_WaitThread(worker,NULL);
    if (mail) SDL_DestroyMutex(mail);
    worker=NULL; mail=NULL;
    closesocket(fd); fd=CLOSED; forget();
#ifdef _WIN32
    WSACleanup();
#endif
}

/* Channels carry trim, high, mid, low and volume. */
int mixer_count(void) { return g_set.single>=2 ? PARAMS : CHANNEL; }
int mixer_allowed(int i) {
    if (g_set.single<2) return i<CHANNEL;
    if (g_set.sharing==2) return !g_set.role;
    if (g_set.sharing==1 && i<CROSS) return i/CHANNEL==g_set.role;
    return 1;
}

float mixer_value(int i) {
    if (i==CROSS) return g_eng.xfade;
    if (i==MASTER) return (g_eng.master_db+12)/18;
    Deck *d=&g_eng.deck[(i/CHANNEL)^assigned_deck_b()];
    int j=i%CHANNEL;
    return j==0 ? (d->trim_db+12)/24 : j==4 ? d->volume : d->eq[j-1];
}

static void write_param(int i,float v) {
    if (i==CROSS) { g_eng.xfade=v; return; }
    if (i==MASTER) { master_manual(v*18-12); return; }
    Deck *d=&g_eng.deck[(i/CHANNEL)^assigned_deck_b()];
    int j=i%CHANNEL;
    if (!j) deck_trim(d,24*v-12);
    else if (j==4) d->volume=v;
    else d->eq[j-1]=v;
}

void mixer_set(int i,float v) {
    if (i<0 || i>=mixer_count() || !mixer_allowed(i)) return;
    write_param(i,fminf(1,fmaxf(0,v)));
}

static uint32_t value(int i) { return (uint32_t)lroundf(fminf(1,fmaxf(0,mixer_value(i)))*60000); }

static void reset_mix(void) {
    for (int i=0;i<PARAMS;i++) {
        cached[i]=value(i);
        if (three_instance()) { version[i]=host_instance()?4:0; continue; }
        int owner=sharing==2 ? !role : (i<CROSS?i/CHANNEL==role:!role);
        version[i]=owner?2+role:0;
    }
}
static void start(uint32_t ip) {
    if (link_active()) return;
    discovery_ip=ip;
#ifdef OD2_BONJOUR
    atomic_store(&bonjour_error,0);
#endif
    configure_host_layout();
    external=g_set.dj_player;
    role=g_set.role; session=g_set.session; sharing=g_set.sharing;
    if (g_set.single!=(external?1:2) && g_set.single!=3 && g_set.single!=4 && !(host_instance() && !external && !g_set.single)) {
        ui_toast(external?"Choose SINGLE DECK for external beats":"Choose a multiplayer layout"); return;
    }
    if (three_instance()) role=g_set.wifi_topology-1;
    reset_cache(); head=cache_tail=0;
    command_sequence=0;
    memset(commands,0,sizeof commands);
    memset(sender,0,sizeof sender);
    memset(clients,0,sizeof clients);
    memset(host_in,0,sizeof host_in);
    client_mask=0;
    rate=g_eng.rate;
    /* Library sharing keeps the host authoritative for master audio. A client
     * may request a temporary local copy for cue/editor preview. */
    wireless=0;
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2,2),&data)) return;
#endif
    fd=socket(AF_INET,SOCK_DGRAM,0);
    if (fd==CLOSED) {
#ifdef _WIN32
        WSACleanup();
#endif
        ui_toast("WiFi socket unavailable"); return;
    }
    int yes=1,buffer=512*1024;
    setsockopt(fd,SOL_SOCKET,SO_RCVBUF,(const char *)&buffer,sizeof buffer);
    struct sockaddr_in local={0};
    local.sin_family=AF_INET; local.sin_port=htons(external?50001:PORT+role);
#ifdef _WIN32
    u_long flag=1; int err=ioctlsocket(fd,FIONBIO,&flag);
#else
    int err=fcntl(fd,F_SETFL,O_NONBLOCK);
#endif
    if (err || (!external && discovery_ip==htonl(INADDR_BROADCAST) &&
                setsockopt(fd,SOL_SOCKET,SO_BROADCAST,(const char *)&yes,sizeof yes)) ||
        bind(fd,(struct sockaddr *)&local,sizeof local)) {
        link_stop(); ui_toast("WiFi port unavailable"); return;
    }
    id=(uint32_t)SDL_GetPerformanceCounter()|1;
    sequence=0; next_send=0; destination=0;
    inbox=outbox=(Control){0}; art_pending=0; art_out.magic=0;
    atomic_store(&quit,0); atomic_store(&gaps,0); atomic_store(&overflows,0);
    atomic_store(&rx.read,0); atomic_store(&rx.write,0);
    atomic_store(&tx.read,0); atomic_store(&tx.write,0);
    reset_mix();
    mail=SDL_CreateMutex();
    if (!mail || !(worker=SDL_CreateThread(network,"Decks LAN",NULL))) {
        link_stop(); ui_toast("WiFi thread unavailable"); return;
    }
    remote_copy_set_cache(g_lib.cache);
    if (sharing==3) remote_copy_start(!role);
}

static void set_leader(unsigned stamp) {
    leader=stamp;
    engine_lock();
    g_eng.deck[0].sync=external || (leader&1)!=(unsigned)role;
    g_eng.deck[0].pll=1;
    engine_unlock();
    next_send=0;
}
void link_toggle_master(void) {
    if (!linked || external) { ui_toast("Connect two Decks4All players first"); return; }
    set_leader(((leader&~1u)+2)|(!(leader&1)));
    ui_toast("Beat master %c",'A'+(leader&1));
}

void link_tick(double now) {
    client_lib_discplay_tick(now);
    /* MIDI Clock send: generate 24 ppqn from the master deck's BPM */
    if (g_set.midi_clock_out) midi_clock_send_tick(now);
    /* MIDI Clock receive: when no WiFi link is active, use MIDI Clock as
     * the external beat source for PLL sync. */
    if (!link_active() || (!linked && !external)) {
        double mc_bpm = midi_clock_bpm();
        if (mc_bpm > 0) {
            engine_lock();
            g_eng.peer_bpm = mc_bpm;
            g_eng.peer_playing = midi_clock_running();
            g_eng.peer_time = now;
            g_eng.peer_phase = 0;
            engine_unlock();
        } else if (!link_active()) {
            return;
        }
    }
    if (!link_active()) return;
    if (!host_instance() && peer && (now-last_seen>(external?3.5:1.5) || (!linked && now-first_seen>2))) {
        forget(); reset_mix();
    }
    Deck *d=&g_eng.deck[0];
    engine_lock();
    double phase=deck_has_grid(d)?deck_beat_phase(d):0, bpm=deck_has_grid(d)?deck_bpm(d):0;
    int playing=d->playing && !d->cue_preview;
    double seconds=d->track && d->track->rate ? d->pos/d->track->rate : 0, speed=1+d->tempo;
    if (last_track!=d->track) { last_track=d->track; track_serial++; art_next=0; art_sent=0; }
    engine_unlock();
    unsigned ms=SDL_GetTicks();
    SDL_LockMutex(mail);
    Control c=inbox, pending[2]; inbox.p[ID]=0;
    if (host_instance()) {
        memcpy(pending,host_in,sizeof pending);
        host_in[0].p[ID]=host_in[1].p[ID]=0;
    }
    SDL_UnlockMutex(mail);
    for (int i=0;!external && i<PARAMS;i++) {
        uint32_t v=value(i);
        if (!mixer_allowed(i)) {
            if (linked && version[i] && v!=cached[i]) write_param(i,cached[i]/60000.f);
        } else if (v!=cached[i]) {
            cached[i]=v;
            version[i]=three_instance() ? (version[i]&~3u)+4+role : (version[i]&~1u)+2+role;
        }
    }
    if (host_instance()) {
        for (int j=0;j<2;j++) {
            Control *in=&pending[j];
            uint32_t *q=in->p;
            unsigned bit=1u<<j;
            if (now-client_seen[j]>1.5) client_mask&=~bit;
            if (!q[ID] || ms-in->when>=500) continue;
            if(q[ACK]!=id) { next_send=0; client_mask&=~bit; continue; }
            if (!(client_mask & bit))          /* first contact: seed per-client lib */
                client_lib_navigate(j, od2_music_dir());
            serve_cache(in,j);
            client_seen[j]=now; client_mask|=bit;
            peer=q[ID]; addr=in->addr;
            receive_controls(q,j);
            for (int i=0;i<PARAMS;i++) {
                uint32_t ver=q[MIX+2*i], v=q[MIX+2*i+1];
                if (v>60000 || ver<=version[i] || ver>=0x7fffffffu) continue;
                version[i]=ver; cached[i]=v; write_param(i,v/60000.f);
            }
        }
        linked=client_mask!=0;
        if (!linked) peer=0;
    }
    uint32_t *p=c.p;
    if (p[ID] && ms-c.when<500 && (external || !peer ||
        (peer==p[ID] && addr.sin_addr.s_addr==c.addr.sin_addr.s_addr && (int32_t)(p[SEQ]-received)>0))) {
        if (!peer) { first_seen=now; next_send=0; }
        peer=p[ID]; addr=c.addr; received=p[SEQ];
        if (!linked) last_seen=now;
        echo=p[SENT]; arrival=c.when;
        unsigned rtt=c.when-p[ECHO]-p[HELD];
        if (external || (p[ACK]==id && p[ECHO] && rtt<=1500)) {
            int first=!linked;
            linked=1; last_seen=now;
            if (sharing==3 && role) read_browser_row(p,now);
            if (sharing==3 && !role) {
                /* Legacy two-device library sharing: device A (role 0) is the
                 * implicit host. The three-device path seeds each client lib
                 * in the host_instance() loop above; that loop never runs here
                 * (topology stays 0), so seed the controller's view on first
                 * contact. Without this, client_libs[1] is empty and the deck
                 * B device sees an empty library and can load nothing. */
                if (first && !client_lib_revision(1))
                    client_lib_navigate(1, od2_music_dir());
                serve_cache(&c,1); receive_controls(p,1);
            }
            if (!external && rtt<400) delay=delay?.85*delay+.15*rtt*.0005:rtt*.0005;
            if (first && wireless) {
                if (!++generation) ++generation;
                atomic_store(&stream,generation); next_send=0;
            }
            engine_lock();
            g_eng.peer_bpm=p[BPM]*.001;
            g_eng.peer_phase=p[PHASE]*.000001;
            g_eng.peer_time=now-delay-(ms-c.when+p[AGE])*.001;
            g_eng.peer_playing=p[PLAY];
            engine_unlock();
            if (first || art_track!=p[TRACK] || !p[GUIDE]) {
                peer_guide=(BeatGuide){0}; art_mask=0; art_track=p[TRACK];
                memcpy(peer_guide.title,p+GUIDE+1+GUIDE_BINS/4,47);
            }
            peer_guide.valid=p[GUIDE]!=0;
            if (peer_guide.valid) {
                unsigned encoded=(p[GUIDE]>>8)&255;
                unsigned shift=(p[GUIDE]>>16)&255;
                peer_guide.key_shift=shift<=24 && shift?(int)shift-12:0;
                peer_guide.detected_key=encoded && encoded<=24?(int)encoded-1:-1;
                memcpy(peer_guide.wave,p+GUIDE+1,GUIDE_BINS);
                collect_art(peer,p[TRACK]);
                peer_guide.when=g_eng.peer_time; peer_guide.phase=g_eng.peer_phase;
                peer_guide.bpm=g_eng.peer_bpm; peer_guide.playing=g_eng.peer_playing;
            }
            if (external) { if (first) set_leader(0); return; }
            /* A arbitrates automatic transfers. Manual changes on either player
             * use a monotonically increasing epoch and deterministic tie-break. */
            if (first || (int32_t)(p[LEADER]-leader)>0) set_leader(p[LEADER]);
            if (!role && !host_instance()) {
                int old=leader&1;
                int a_ready=playing && bpm>0,b_ready=p[PLAY] && p[BPM];
                int changed=old?(peer_track!=p[TRACK] || (other_play && !p[PLAY])):
                    (local_track!=track_serial || (previous_play && !playing));
                int started=old?(!previous_play && a_ready):(!other_play && b_ready);
                if ((old?a_ready:b_ready) && ((changed && !first) ||
                    ((first || started) && !(old?b_ready:a_ready))))
                    set_leader(((leader&~1u)+2)|!old);
                previous_play=a_ready; other_play=b_ready; peer_track=p[TRACK]; local_track=track_serial;
            }
            for (int i=0;i<PARAMS;i++) {
                uint32_t ver=p[MIX+2*i], v=p[MIX+2*i+1];
                if (v>60000 || ver<=version[i] || ver>=0x7fffffffu) continue;
                if ((sharing==2 && !role) || (sharing==1 && i<CROSS && i/CHANNEL==role)) continue;
                version[i]=ver; cached[i]=v; write_param(i,v/60000.f);
            }
        }
    }
    if(sharing==3 && role) drain_cache(now);
    if (external || now<next_send) return;
    next_send=now+(peer?.025:.25);
    sent_at[(sequence+1)%64]=now;
    Control out={{CONTROL_MAGIC,session,sharing,wireless,rate,0,role,id,peer,++sequence,0,echo,
        arrival,(uint32_t)lround(bpm*1000),(uint32_t)((phase-floor(phase))*1000000),playing,
        leader,track_serial},ms,{0}};
    /* Sixteen seconds of low-resolution peaks at 50 Hz. No remote decoder.
     * Values are sampled in playback time, so zoom is independent on each unit. */
    Track *t=d->track;
    /* Three-device clients still render the host's guide as their deck
     * wavetable.  They need the peak data even though their cache/control
     * payload uses the library-sharing layout. */
    if ((sharing!=3 || host_instance()) && linked && t && t->wave && t->rate>0) {
        unsigned char *bins=(unsigned char *)(out.p+GUIDE+1);
        int cols=atomic_load(&t->wave_cols);
        out.p[GUIDE]=1u | ((unsigned)(d->key_shift+12)<<16);
        if (atomic_load_explicit(&t->analysed,memory_order_acquire) && t->key_det>=0 && t->key_det<24)
            out.p[GUIDE]|=(unsigned)(t->key_det+1)<<8;
        for (int i=0;i<GUIDE_BINS;i++) {
            int j=(int)((seconds+(i-GUIDE_BINS/2)*speed/50.)*WAVE_CPS);
            for (int k=j;k<j+3;k++) if ((unsigned)k<(unsigned)cols)
                for (int band=0;band<NBANDS;band++)
                    if (bins[i]<t->wave[k*NBANDS+band]) bins[i]=t->wave[k*NBANDS+band];
        }
        snprintf((char *)(bins+GUIDE_BINS),48,"%.47s",t->title);
    }
    out.addr.sin_family=AF_INET;
    out.addr.sin_port=htons(PORT+!role);
    out.addr.sin_addr.s_addr=discovery_ip;
    if (peer && (linked || sequence%5!=1)) out.addr=addr;
    for (int i=0;i<PARAMS;i++) {
        out.p[MIX+2*i]=version[i]; out.p[MIX+2*i+1]=cached[i];
    }
    if(sharing==3 && role) {
        uint32_t *q=out.p+GUIDE+1;
        out.p[GUIDE]=0;
        q[0]=CACHE_MAGIC; q[1]=folder; q[2]=g_remote_lib_n;
        for(int i=0;i<2;i++) { q[3+i*2]=loaded[i]; q[4+i*2]=mirrors[i].wave_cols; }
        q[7]=queued<0?0:queued_revision; q[8]=queued;
        q[9]=loaded[2]; q[10]=mirrors[2].wave_cols;
        uint32_t *input=out.p+CTRL_INPUT;
        input[0]=INPUT_MAGIC;
        input[DUAL+6]=BROWSER_MAGIC;
        encode_stick(input+1,d);
        if(layout_double_multiplayer()) {
            input[DUAL]=DUAL_MAGIC;
            encode_stick(input+DUAL+1,&g_eng.deck[1]);
            for(int k=0;k<2;k++)
                input[DUAL+4+k]=(g_eng.fx_type[k][0]+1) | ((g_eng.fx_type[k][1]+1)<<8);
        }
        input[4]=command_sequence;
        memcpy(input+5,commands,sizeof commands);
    }
    ArtPacket art={0};
    if (sharing!=3 && linked && t && now>=art_next && atomic_load_explicit(&t->cover_ready,memory_order_acquire)) {
        unsigned part=t->cover.valid?art_sent%PARTS:PARTS;
        art.magic=htonl(ART_MAGIC); art.source=htonl(id); art.target=htonl(host_instance()?0:peer);
        art.track=htonl(track_serial); art.part=htonl(part);
        snprintf(art.title,sizeof art.title,"%.95s",t->title);
        snprintf(art.artist,sizeof art.artist,"%.95s",t->artist);
        snprintf(art.key,sizeof art.key,"%.15s",t->key);
        if (part<PARTS)
            for (int j=0;j<PIXELS;j++) art.pixels[j]=htons(t->cover.pixels[part*PIXELS+j]);
        art_sent++;
        if (part>=PARTS-1) art_next=now+(art_sent<2*PARTS && part<PARTS?.25:4.);
    }
    SDL_LockMutex(mail);
    art_out=art;
    outbox=out; destination=atomic_load(&stream);
    SDL_UnlockMutex(mail);
}

const char *link_name(int i) {
    static const char *names[]={"Device role","Session ID","Library sharing","Network connection","Peer status","Audio ownership","Beat master","Beat source","Network drops"};
    return names[i];
}
void link_value(int i,char *b,size_t n) {
    static const char *modes[]={"BOTH PLAYERS","OWN CHANNEL","A CONTROLS MIX","LIBRARY SHARING"};
    if (i==0) {
        if (g_set.sharing==3 && g_set.wifi_topology>0) {
            static const char *top[] = {"TWO PLAYERS","HOST","DECK A","DECK B"};
            snprintf(b,n,"%s",top[g_set.wifi_topology]);
        } else snprintf(b,n,"%c",'A'+g_set.role);
    }
    if (i==1) snprintf(b,n,"%02d",g_set.session+1);
    if (i==2) snprintf(b,n,"%s",modes[g_set.sharing]);
    if (i==3) snprintf(b,n,"%s",link_active()?"DISCONNECT":"CONNECT");
    if (i==4) {
        if (linked && external) snprintf(b,n,"%.2f BPM",g_eng.peer_bpm);
        else if (linked && host_instance()) snprintf(b,n,"CONNECTED  %s",client_mask==3?"A + B":client_mask==1?"A":"B");
        else if (linked) snprintf(b,n,"%s   %.1f ms RTT",inet_ntoa(addr.sin_addr),delay*2000);
#ifdef OD2_BONJOUR
        else if (link_active() && atomic_load(&bonjour_error)==kDNSServiceErr_PolicyDenied)
            snprintf(b,n,"ALLOW LOCAL NETWORK ACCESS");
#if defined(__IPHONEOS__)
        else if (link_active() && !external && !discovery_ip && !host_instance())
            snprintf(b,n,"%s / TAP FOR IP",role?"BONJOUR SEARCH":"WAITING");
#endif
        else if (link_active() && atomic_load(&bonjour_error))
            snprintf(b,n,"BONJOUR UNAVAILABLE");
        else if (link_active() && !external && !role)
            snprintf(b,n,"WAITING FOR PLAYERS");
#endif
        else snprintf(b,n,"%s",link_active()?"SEARCHING":"OFFLINE");
    }
    if (i==5) {
        if (g_set.sharing == 3) {
            if (g_set.wifi_topology == 1) snprintf(b,n,"HOST MASTER / CLIENT CUE COPIES");
            else if (g_set.wifi_topology == 2) snprintf(b,n,"HOST MASTER / DECK A CUE");
            else if (g_set.wifi_topology == 3) snprintf(b,n,"HOST MASTER / DECK B LOCAL CUE");
            else snprintf(b,n,"DEVICE A MASTER / CLIENT CUE");
        }
        else snprintf(b,n,"LOCAL OUTPUTS");
    }
    if (i==6) snprintf(b,n,"%s",!linked?"AUTO":external?"EXTERNAL":leader&1?"B  /  SWITCH":"A  /  SWITCH");
    if (i==7) {
        if (g_set.dj_player) snprintf(b,n,"DJ LINK IN  %d",g_set.dj_player);
        else snprintf(b,n,"DECKS4ALL");
    }
    if (i==8) snprintf(b,n,"%u / %u",atomic_load(&gaps),atomic_load(&overflows));
}
#ifdef __IPHONEOS__
extern void ios_request_peer(void (*connect_to)(uint32_t));
static void manual_connect(uint32_t ip) {
    link_stop();
    start(ip);
}
#endif
void link_change(int i,int dir) {
#ifdef __IPHONEOS__
    if (i==4 && link_active() && !linked && !external && !host_instance()) {
        ios_request_peer(manual_connect);
        return;
    }
#endif
    if (i==4 || i==8) return;
    if ((g_set.single==3 || g_set.single==4) && (i==2 || i==5 || i==7)) {
        ui_toast("Double Deck Host uses library sharing and host audio"); return;
    }
    if (i==6) { link_toggle_master(); return; }
    if (i==3) {
        if (link_active()) { link_stop(); return; }
#ifdef OD2_LOOPBACK_TEST
        start(htonl(INADDR_LOOPBACK));
#elif defined(__IPHONEOS__) || defined(OD2_BONJOUR_TEST)
        start(0); /* Bonjour alone, no UDP broadcast */
#else
        start(htonl(INADDR_BROADCAST));
#endif
        return;
    }
    link_stop();
    if (i==7) g_set.dj_player=(g_set.dj_player+dir+7)%7;
    if (i==5) {
        /* Audio is always local. This row only toggles optional host-library
         * browsing; it never enables a PCM transport. */
        g_set.wireless = 0;
        g_set.sharing = g_set.sharing == 3 ? 0 : 3;
    }
    if (i==0) {
        engine_lock();
        if (g_set.sharing==3 && g_touch && g_set.single>=3)
            g_set.wifi_topology = g_set.wifi_topology==2 ? 3 : 2;
        else if (g_set.sharing==3) g_set.wifi_topology = g_set.wifi_topology ? (g_set.wifi_topology%3)+1 : 1;
        else g_set.role^=1;
        engine_unlock();
    }
    if (i==1) g_set.session=(g_set.session+dir+32)%32;
    if (i==2) {
        int at=0; while (at<4 && sharing_order[at]!=g_set.sharing) at++;
        at=(at+(dir>0?1:3))%4; g_set.sharing=sharing_order[at];
    }
}
