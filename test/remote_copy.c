/* src/remote_copy.c over loopback: a client that asks for tracks, a host that
 * serves them, and raw sockets standing in for devices that left or froze. */
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
static int replace(const char *a,const char *b) { return rename(a,b); }
/* As on Windows, where rename() does not replace a file. */
static int rename_keeps(const char *a,const char *b) { if (!access(b,F_OK)) { errno=EEXIST; return -1; } return rename(a,b); }
#define rename rename_keeps
#include "../src/remote_copy.c"
#undef rename
#include <sys/wait.h>
#include <time.h>

int plat_mkdir(const char *p) { return mkdir(p,0755); }
int plat_replace_file(const char *a,const char *b) { return replace(a,b); }
void od2_log(const char *f,...) { (void)f; }

static int failures;
#define CHECK(ok,...) do { int pass_=!!(ok); fprintf(stderr,"%s ",pass_?"  ok  ":"  FAIL"); \
    fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); if (!pass_) failures++; } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec/1e9; }
static struct sockaddr_in at(const char *ip) {
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(COPY_PORT); inet_pton(AF_INET,ip,&a.sin_addr); return a;
}
static int dial(void) {
    struct sockaddr_in a=at("127.0.0.1"); int s=socket(AF_INET,SOCK_STREAM,0);
    if (connect(s,(struct sockaddr *)&a,sizeof a)) { close(s); return -1; }
    return s;
}
static void make(const char *name,char fill,size_t n) { FILE *f=fopen(name,"wb"); for (size_t i=0;i<n;i++) fputc(fill+i%7,f); fclose(f); }
static int same(const char *a,const char *b) {
    FILE *f=fopen(a,"rb"),*g=fopen(b,"rb"); int x=0,y=0;
    while (f && g && x==y && x!=EOF) { x=fgetc(f); y=fgetc(g); }
    int ok=f && g && x==y; if (f) fclose(f); if (g) fclose(g); return ok;
}
static int files_open(void) { int n=0; for (int i=0;i<256;i++) if (fcntl(i,F_GETFD)!=-1) n++; return n; }

/* The host's library: row 0 is a small file, 1 is another, 2 does not end soon. */
static const char *ROWS[]={"small.WAV","other.mp3","big.flac"};
int link_remote_copy_path(int slot,int index,unsigned revision,char *out,size_t n) {
    if (slot!=1 || revision!=7 || index<0 || index>2) return 0;
    snprintf(out,n,"%s",ROWS[index]); return 1;
}
static int get(int index,double limit,char *path) {
    struct sockaddr_in a=at("127.0.0.1"); int deck=-1; double end=now()+limit;
    remote_copy_request(&a,1,index,7,1);
    while (now()<end) { if (remote_copy_take(path,1200,&deck)) return deck==1; SDL_Delay(5); }
    return 0;
}
static double stopping(void) { double t=now(); remote_copy_stop(); return now()-t; }

int main(void) {
    alarm(90);
    mkdir("cache",0755); mkdir("cache/remote",0755);
    make("small.WAV",'a',400000); make("other.mp3",'k',700000); make("big.flac",'q',80000000);
    make("cache/remote/track-1.wav",'z',10);          /* left by an earlier session */
    pid_t pid=fork();
    if (!pid) { remote_copy_start(1); for (;;) SDL_Delay(100); }
    SDL_Delay(300);
    char p[1200]="",q[1200]="";
    remote_copy_set_cache("cache"); remote_copy_start(0);
    CHECK(get(0,5,p) && same(p,"small.WAV"),"a copy arrives and is complete (%s)",p);
    CHECK(!get(9,3,q),"a row that is not there is refused");
    CHECK(get(1,5,q) && same(q,"other.mp3") && strcmp(p,q),"the next copy works after that");
    struct sockaddr_in a=at("127.0.0.1"); int deck;
    remote_copy_request(&a,1,2,7,1); SDL_Delay(20);
    CHECK(get(0,5,q) && same(q,"small.WAV"),"another LOAD replaces a copy that is still running");
    SDL_Delay(300); CHECK(!remote_copy_take(q,sizeof q,&deck),"and the replaced one never shows up");

    int mute=dial(); double t=now(); int ok=get(1,20,q);
    CHECK(ok && now()-t<12,"a device that connects and says nothing does not block the others (%.1f s)",now()-t);
    if (mute>=0) close(mute);

    a=at("192.0.2.1"); remote_copy_request(&a,1,0,7,1); SDL_Delay(200);
    t=stopping(); CHECK(t<1,"a client stops at once though its host is gone (%.2f s)",t);
    kill(pid,SIGKILL); waitpid(pid,NULL,0);

    pid=fork();                                       /* the host's side; a hang must not take the test with it */
    if (!pid) {
        alarm(40); failures=0; remote_copy_start(1); SDL_Delay(300);
        int before=files_open();
        for (int i=0;i<30;i++) { int s=dial(); char junk[20]={0}; if (s>=0) { send(s,junk,sizeof junk,0); close(s); } }
        SDL_Delay(500);
        CHECK(files_open()==before,"30 bad requests leave no file open (%d more)",files_open()-before);
        int s=dial(); SDL_Delay(200);
        t=stopping(); CHECK(t<1,"a host stops at once though a client says nothing (%.2f s)",t); close(s);
        remote_copy_start(1); SDL_Delay(300); s=dial();
        CopyRequest r={htonl(COPY_MAGIC),htonl(1),htonl(2),htonl(7),htonl(1)}; send(s,&r,sizeof r,0); SDL_Delay(400);
        t=stopping(); CHECK(t<1,"and though a client stopped reading (%.2f s)",t);
        exit(failures);
    }
    int st=0; waitpid(pid,&st,0);
    CHECK(WIFEXITED(st),"the host did not hang");
    if (!WIFEXITED(st) || WEXITSTATUS(st)) failures++;
    fprintf(stderr,"remote_copy: %s\n",failures?"FAILED":"ok");
    return failures!=0;
}
