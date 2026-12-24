/* deck_follow(): a client's copy of the host's track keeps the host's place.
 * The clock is simulated, so the result does not depend on this machine. The
 * host is a few lines of arithmetic; its positions arrive as over WiFi: 40 a
 * second, uneven by +-15 ms, some lost, some late. The copy is a real deck. */
#define main decks4all_main
#include "../src/main.c"
#undef main

static int failures;
#define CHECK(ok,...) do { int pass_=!!(ok); fprintf(stderr,"%s ",pass_?"  ok  ":"  FAIL"); \
    fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); if (!pass_) failures++; } while (0)
enum { RATE=48000, STEP=64 };
static Deck host;                     /* as in remote_decks: a track of 1000 frames a second */
static double t, pos, motion;         /* motion: what the host's platter does, 0 = still */
static double drift=1.0001;           /* two sound cards never agree */
static int lost, late;                /* percent of the samples */
static double way=.03;                /* what an answer usually needs, there and back */
static Deck *copy;

static double unit(void) { static uint32_t x=12345; x=x*1664525u+1013904223u; return (x>>8)/(double)(1<<24); }
static double loop_in(void) { return host.loop_start/1000; }
static double loop_out(void) { return host.loop_end/1000; }

typedef struct { double worst, mean, ripple; int skips; } Result;
/* Run for `s` seconds; judge the last `judged` of them. A skip is any move of
 * the copy that its speed does not explain, but for the loop's own. */
static Result run(double s,double judged) {
    static double next; Result r={0}; long n=0; double lo=9,hi=-9; int jumps=atomic_load(&copy->jumps), wraps=0;
    for (double end=t+s;t<end;) {
        if (t>=next) {
            next=t+.025; double x=unit()*100;
            if (x>=lost) {
                double held=x<100-late?0:.2;
                host.cur_speed=motion;
                deck_follow(copy,&host,fmax(0,pos+(unit()-.5)*.03*motion-held*motion),link_answer_late(way+unit()*.02+held));
            }
        }
        double was=copy->pos, dt=STEP/(double)RATE; float out[STEP*2];
        engine_render(out,STEP);
        t+=dt; pos+=motion*drift*dt;
        if (host.loop_on && pos>=loop_out()) { pos-=loop_out()-loop_in(); wraps++; }
        if (t<end-judged) { jumps=atomic_load(&copy->jumps); wraps=0; continue; }
        double e=copy->pos/RATE-pos, moved=(copy->pos-was)/RATE;
        if (host.loop_on) { double len=loop_out()-loop_in(); e-=len*round(e/len); moved-=len*round(moved/len); }
        r.worst=fmax(r.worst,fabs(e)); r.mean+=e; n++;
        if (fabs(moved-copy->cur_speed*dt)>.004) r.skips++;
        lo=fmin(lo,copy->cur_speed); hi=fmax(hi,copy->cur_speed);
    }
    jumps=atomic_load(&copy->jumps)-jumps-wraps-1;       /* (at the edges one of them may count a wrap the other does not) */
    if (jumps>0) r.skips+=jumps;
    r.mean/=n; r.ripple=hi-lo; return r;
}
static void holds(const char *what,double settle) {
    Result r=run(settle+4,4);
    CHECK(r.worst<.02 && r.skips==0,"%s: within %.1f ms, on average %+.1f ms, %d skips, speed moves %.2f %%",what,r.worst*1000,r.mean*1000,r.skips,r.ripple*100);
}
static void platter(double tempo,double m) { host.tempo=tempo; motion=m; host.playing=m!=0; }

int main(int argc,char **argv) {
    if (argc!=2) return 2;
    SDL_Init(0); setenv("OD2_DATA","data",1); g_desktop=1;
    engine_open(RATE,STEP,1); load_settings();
    g_set.single=2; g_set.sharing=3; g_set.wifi_topology=0; g_set.role=1;
    copy=&g_eng.deck[1]; g_eng.pfl[1]=1;
    Track *tr=track_load(argv[1],RATE,".",1);
    for (int i=0;i<1000 && atomic_load(&tr->decode_state)==0;i++) SDL_Delay(10);
    deck_load(copy,tr);
    host.track=&(Track){.rate=1000}; host.keylock=1;

    pos=5; platter(0,0); run(.2,.1);
    CHECK(!copy->playing && fabs(copy->pos/RATE-5)<.02,"a host that stands still: the copy waits at its place (%.3f of 5.000 s)",copy->pos/RATE);
    platter(0,1); holds("PLAY",.5);
    pos+=8*.5; holds("a jump of 8 beats",.3);
    pos+=.23; holds("a jump of half a beat",.5);
    pos-=.1; holds("a tenth of a second back",.5);
    pos+=.045; holds("45 ms ahead, too little for a jump: steered away",3);
    platter(.08,1.08); holds("tempo +8 %",.5);
    platter(-.06,.94); holds("tempo -6 %",.5);
    host.keylock=0; holds("without key lock",.5); host.keylock=1;
    platter(0,1);
    host.loop_start=round(pos*1000); host.loop_end=host.loop_start+2000; host.loop_on=1; holds("a loop of 4 beats",.5);
    host.loop_end=host.loop_start+500; if (pos>=loop_out()) pos=loop_in()+fmod(pos-loop_in(),.5); holds("halved twice",.5);
    host.loop_end=host.loop_start+62; pos=loop_in(); holds("a roll of 1/8 beat",.5);
    host.loop_on=0; holds("the loop off",.5);
    pos=30; host.loop_start=20000; host.loop_end=22000; host.loop_on=1; pos=21; holds("back into a loop far away",.5);
    host.loop_on=0; holds("out of it",.5);
    lost=30; holds("30 % of the packets lost",.5);
    lost=0; late=10; holds("10 % of them late by 200 ms",.5); late=0;
    way=.3; pos+=.2; holds("a slow network, every answer takes 0.3 s",1.5); way=.03;
    /* for a while every packet is held up: what cannot be due to that still counts */
    holds("a quick network again",.5); late=100; pos+=2; run(.3,.1);
    CHECK(fabs(copy->pos/RATE-pos)<.3,"all packets late, and a jump of 4 beats: it is not missed (%.2f s off)",copy->pos/RATE-pos);
    late=0; holds("on time again",1); late=100; pos+=.15; platter(0,0); run(.3,.1);
    CHECK(!copy->playing && fabs(copy->pos/RATE-pos)<.02,"late, but the host stands still: that is where it is (%.0f ms off)",(copy->pos/RATE-pos)*1000);
    late=0; platter(0,1); holds("and on",1);
    lost=100; double from=copy->pos; Result r=run(1,1);
    CHECK(copy->playing && r.skips==0 && r.worst<.03,"no packets for a second: it plays on, %.1f ms off, %d skips",r.worst*1000,r.skips);
    CHECK(copy->pos>from+.9*RATE,"and it did move");
    lost=0; holds("they are back",.5);
    host.playing=0; motion=-3; run(.4,.1); r=run(.4,.4);
    CHECK(copy->cur_speed<-1 && r.worst<.12,"a scratch on a stopped deck is heard (speed %.1f, within %.0f ms)",copy->cur_speed,r.worst*1000);
    platter(0,0); run(.3,.1);
    CHECK(!copy->playing && fabs(copy->pos/RATE-pos)<.02,"PAUSE");
    copy->jog=1; run(.3,.1);
    CHECK(fabs(copy->pos/RATE-pos)<.02,"this device's own stick does not move the copy"); copy->jog=0;
    /* the copy is still being decoded and does not have that place yet */
    int64_t all=atomic_load(&tr->frames_ready); double here=pos;
    platter(0,0); pos=1; run(.3,.1); atomic_store(&tr->frames_ready,10*RATE); atomic_store(&tr->decode_state,0);
    pos=100; platter(0,1); run(.3,.1);
    CHECK(!copy->playing,"a place that is not decoded yet: silence, not another part of the track (plays %.1f s)",copy->pos/RATE);
    atomic_store(&tr->frames_ready,all); atomic_store(&tr->decode_state,1); holds("now it is",.5); pos=here;
    platter(0,1); run(1,.1); deck_follow_stop(copy,1); from=copy->pos;
    { float out[4800*2]; engine_render(out,4800); }
    CHECK(copy->playing && !copy->follow && fabs(copy->pos-from-4800)<200,"let go while playing: it goes on at normal speed");
    deck_follow_stop(copy,0); CHECK(!copy->playing,"or it stops");
    engine_close();
    fprintf(stderr,"follow: %s\n",failures?"FAILED":"ok");
    return failures!=0;
}
