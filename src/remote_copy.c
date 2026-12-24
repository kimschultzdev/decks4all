/* SPDX-License-Identifier: GPL-3.0-or-later
 * Temporary track copies for the library-sharing headphone cue.
 * The host remains the audio master; this transport only copies a source file
 * to the controller so it can render its local cue/editor preview.
 */
#ifdef _WIN32
#include <winsock2.h>
#include <sys/stat.h>
typedef SOCKET CopySocket;
#define COPY_CLOSED INVALID_SOCKET
#define copy_close closesocket
#elif defined(__SWITCH__)
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
typedef int CopySocket;
#define COPY_CLOSED (-1)
#define copy_close close
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
typedef int CopySocket;
#define COPY_CLOSED (-1)
#define copy_close close
#endif
#include "od2.h"
#include "plat.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

#ifndef OD2_LINK_PORT
#define OD2_LINK_PORT 46820
#endif
#define COPY_PORT (OD2_LINK_PORT + 2)
#define COPY_MAGIC 0x44344331u
#define COPY_REPLY 0x44344332u
#define COPY_PORTABLE_NAME 64

typedef struct {
    uint32_t magic, slot, index, revision, deck;
} CopyRequest;

typedef struct {
    uint32_t magic, status, size_hi, size_lo, name_len;
    char name[COPY_PORTABLE_NAME];
} CopyReply;

static SDL_Thread *copy_thread;      /* the server, or the client's transfer */
static atomic_int copy_stop;         /* ends whatever copy_thread waits for */
static char copy_cache[1024];

/* Client. The UI thread owns all of this but `result`, which the transfer sets
 * last: copy_ready is complete by then. One transfer runs at a time. */
enum { COPY_IDLE, COPY_RUNNING, COPY_DONE, COPY_REFUSED, COPY_FAILED };
typedef struct { struct sockaddr_in peer; CopyRequest q; int deck; unsigned serial; } CopyJob;
static CopyJob copy_job, copy_wanted;   /* the running one, and the last one asked for */
static int copy_want, copy_tries;
static Uint32 copy_retry_at;
static atomic_int copy_result;
static char copy_ready[1200];

/* Implemented by link.c so the transfer validates the client's current
 * per-client library revision before reading a host path. */
extern int link_remote_copy_path(int slot, int index, unsigned revision, char *out, size_t n);

/* No call here may wait on the other device for longer than this: the network
 * can go away at any time, and stopping must stay quick. */
#define COPY_IDLE_MS 5000

static int unblock(CopySocket s) {
#ifdef _WIN32
    u_long on=1; return ioctlsocket(s,FIONBIO,&on)==0;
#else
    return fcntl(s,F_SETFL,O_NONBLOCK)==0;
#endif
}
static int would_block(void) {
#ifdef _WIN32
    int e=WSAGetLastError(); return e==WSAEWOULDBLOCK || e==WSAEINPROGRESS;
#else
    return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS || errno==EINTR;
#endif
}
/* 1 when the socket can go on; 0 after `ms` without that, or when stopped. */
static int ready(CopySocket s, int writing, Uint32 ms) {
    Uint32 t0=SDL_GetTicks();
    while(!atomic_load(&copy_stop) && SDL_GetTicks()-t0<ms) {
        fd_set set,bad; FD_ZERO(&set); FD_SET(s,&set); FD_ZERO(&bad); FD_SET(s,&bad);
        struct timeval tv={0,50000};
        int n=select((int)s+1,writing?NULL:&set,writing?&set:NULL,&bad,&tv);
        if(n>0) return 1;
        if(n<0 && !would_block()) return 0;
    }
    return 0;
}
static int send_all(CopySocket s, const void *buf, size_t n) {
    const char *p=buf;
    while(n) {
        if(!ready(s,1,COPY_IDLE_MS)) return 0;
        int k=(int)send(s,p,n>16384?16384:n,0);
        if(k<0 && would_block()) continue;
        if(k<=0) return 0;
        p+=k; n-=k;
    }
    return 1;
}
static int recv_all(CopySocket s, void *buf, size_t n) {
    char *p=buf;
    while(n) {
        if(!ready(s,0,COPY_IDLE_MS)) return 0;
        int k=(int)recv(s,p,n>16384?16384:n,0);
        if(k<0 && would_block()) continue;
        if(k<=0) return 0;
        p+=k; n-=k;
    }
    return 1;
}
static CopySocket tcp_connect(const struct sockaddr_in *peer) {
    for(int attempt=0;attempt<20 && !atomic_load(&copy_stop);attempt++) {
        CopySocket s=socket(AF_INET,SOCK_STREAM,0);
        if(s==COPY_CLOSED) return COPY_CLOSED;
        struct sockaddr_in a=*peer; a.sin_port=htons(COPY_PORT);
        int ok=unblock(s), waited=0;
        if(ok && connect(s,(struct sockaddr *)&a,sizeof a)!=0) {
            int err=0;
#ifdef _WIN32
            int len=sizeof err;
#else
            socklen_t len=sizeof err;
#endif
            waited=would_block();
            ok=waited && ready(s,1,COPY_IDLE_MS) && getsockopt(s,SOL_SOCKET,SO_ERROR,(char *)&err,&len)==0;
            if(waited && !ok) attempt=20;             /* no answer at all: the host is not there */
            if(err) ok=0;
        }
        if(ok) return s;
        copy_close(s);
        SDL_Delay(50);
    }
    return COPY_CLOSED;
}
static CopySocket tcp_listener(void) {
    CopySocket s=socket(AF_INET,SOCK_STREAM,0);
    if(s==COPY_CLOSED) return COPY_CLOSED;
    int one=1; setsockopt(s,SOL_SOCKET,SO_REUSEADDR,(const char *)&one,sizeof one);
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(COPY_PORT);
    if(bind(s,(struct sockaddr *)&a,sizeof a)<0 || listen(s,2)<0) { copy_close(s); return COPY_CLOSED; }
    return s;
}
static int ext_for(const char *path,char *out,size_t n) {
    const char *dot=strrchr(path,'.');
    if(!dot || !dot[1] || strlen(dot+1)>=n) return 0;
    snprintf(out,n,"%s",dot+1);
    for(char *p=out;*p;p++) if(*p>='A'&&*p<='Z') *p=(char)(*p-'A'+'a');
    return 1;
}
static int serve_one(CopySocket listener) {
    struct sockaddr_in from={0};
#ifdef _WIN32
    int fl=sizeof from;
#else
    socklen_t fl=sizeof from;
#endif
    CopySocket s=accept(listener,(struct sockaddr *)&from,&fl);
    if(s==COPY_CLOSED) return 1;
    CopyRequest q;
    if(!unblock(s) || !recv_all(s,&q,sizeof q) || q.magic!=htonl(COPY_MAGIC)) { copy_close(s); return 1; }
    char path[1024]; int found=0;
    for(int tries=0;tries<20 && !found && !atomic_load(&copy_stop);tries++) {
        found=link_remote_copy_path(ntohl(q.slot),ntohl(q.index),ntohl(q.revision),path,sizeof path);
        if(!found) SDL_Delay(50);
    }
    struct stat st={0};
    char ext[32]={0};
    if(found && stat(path,&st)==0 && S_ISREG(st.st_mode) && ext_for(path,ext,sizeof ext)) {
        CopyReply r={htonl(COPY_REPLY),htonl(0),htonl((uint32_t)((uint64_t)st.st_size>>32)),htonl((uint32_t)st.st_size),htonl((uint32_t)strlen(ext)),{0}};
        snprintf(r.name,sizeof r.name,"%s",ext);
        if(!send_all(s,&r,sizeof r)) { copy_close(s); return 1; }
        FILE *f=fopen(path,"rb");
        if(f) {
            char buf[16384]; size_t n;
            while((n=fread(buf,1,sizeof buf,f))>0) if(!send_all(s,buf,n)) break;
            fclose(f);
        }
    } else {
        CopyReply r={htonl(COPY_REPLY),htonl(1),0,0,0,{0}};
        send_all(s,&r,sizeof r);
    }
    copy_close(s);
    return 1;
}
static int copy_server(void *unused) {
    (void)unused;
    CopySocket listener=tcp_listener();
    if(listener==COPY_CLOSED) return 0;
    while(!atomic_load(&copy_stop)) {
        fd_set set; FD_ZERO(&set); FD_SET(listener,&set);
        struct timeval tv={0,200000};
#ifdef _WIN32
        int ready=select(0,&set,NULL,NULL,&tv);
#else
        int ready=select(listener+1,&set,NULL,NULL,&tv);
#endif
        if(ready>0 && FD_ISSET(listener,&set)) serve_one(listener);
    }
    copy_close(listener);
    return 0;
}
static int fetch(const CopyJob *job) {
    CopySocket s=tcp_connect(&job->peer);
    if(s==COPY_CLOSED) return COPY_FAILED;
    CopyReply r;
    if(!send_all(s,&job->q,sizeof job->q) || !recv_all(s,&r,sizeof r) || ntohl(r.magic)!=COPY_REPLY) { copy_close(s); return COPY_FAILED; }
    uint64_t size=((uint64_t)ntohl(r.size_hi)<<32)|ntohl(r.size_lo);
    if(ntohl(r.status) || !size || size>(uint64_t)2*1024*1024*1024) { copy_close(s); return COPY_REFUSED; }
    char ext[32]; snprintf(ext,sizeof ext,"%.31s",r.name);
    for(char *p=ext;*p;p++) if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9'))) *p='_';   /* it becomes part of a path */
    char dir[1040],part[1200];
    snprintf(dir,sizeof dir,"%s/remote",copy_cache); plat_mkdir(dir);
    snprintf(part,sizeof part,"%s/.track-%u.part",dir,job->serial);
    snprintf(copy_ready,sizeof copy_ready,"%s/track-%u.%s",dir,job->serial,ext);
    FILE *f=fopen(part,"wb");
    if(!f) { copy_close(s); return COPY_FAILED; }
    char buf[16384]; uint64_t left=size;
    while(left) {
        size_t want=left>sizeof buf?sizeof buf:(size_t)left;
        if(!recv_all(s,buf,want) || fwrite(buf,1,want,f)!=want) break;
        left-=want;
    }
    int written=fclose(f)==0; copy_close(s);
    if(left || !written) { remove(part); return COPY_FAILED; }
    return plat_replace_file(part,copy_ready)==0?COPY_DONE:COPY_FAILED;
}
static int copy_client(void *unused) {
    (void)unused;
    atomic_store(&copy_result,fetch(&copy_job));
    return 0;
}
void remote_copy_start(int host) {
#ifdef _WIN32
    static int winsock_ready;
    if (!winsock_ready) { WSADATA w; winsock_ready = WSAStartup(MAKEWORD(2,2), &w) == 0; }
#else
    signal(SIGPIPE,SIG_IGN);
#endif
    remote_copy_stop();
    atomic_store(&copy_stop,0);
    if(host) copy_thread=SDL_CreateThread(copy_server,"Track copy",NULL);
}
void remote_copy_stop(void) {
    atomic_store(&copy_stop,1);
    if(copy_thread) SDL_WaitThread(copy_thread,NULL);
    copy_thread=NULL; copy_want=0;
    atomic_store(&copy_result,COPY_IDLE);
}
void remote_copy_set_cache(const char *cache) { snprintf(copy_cache,sizeof copy_cache,"%s",cache?cache:""); }
/* Client: ask for a copy. It replaces an earlier request; remote_copy_take()
 * does the work, so nothing here waits. */
void remote_copy_request(const struct sockaddr_in *peer,int slot,int index,unsigned revision,int deck) {
    static unsigned serial;
    if(!peer || index<0) return;
    copy_wanted=(CopyJob){*peer,{htonl(COPY_MAGIC),htonl((uint32_t)slot),htonl((uint32_t)index),htonl(revision),htonl((uint32_t)deck)},deck,++serial};
    copy_want=1; copy_tries=0; copy_retry_at=SDL_GetTicks();
    if(atomic_load(&copy_result)==COPY_RUNNING) atomic_store(&copy_stop,1);
}
/* Client, every frame: 1 once, when the last copy asked for is complete. A
 * transfer the network broke is tried again; one the host refused is not. */
int remote_copy_take(char *path,size_t n,int *deck) {
    int result=atomic_load(&copy_result);
    if(!path || !n || result==COPY_RUNNING) return 0;
    if(result!=COPY_IDLE) {
        SDL_WaitThread(copy_thread,NULL); copy_thread=NULL;      /* it is at its end */
        atomic_store(&copy_result,COPY_IDLE); atomic_store(&copy_stop,0);
        if(copy_want && copy_job.serial==copy_wanted.serial) {
            if(result==COPY_FAILED) copy_retry_at=SDL_GetTicks()+(copy_tries<4?500u<<copy_tries:8000u), copy_tries++;
            else copy_want=0;
            if(result==COPY_DONE) { snprintf(path,n,"%s",copy_ready); if(deck) *deck=copy_job.deck; return 1; }
        } else if(result==COPY_DONE) remove(copy_ready);         /* another one was asked for meanwhile */
    }
    if(copy_want && (int32_t)(SDL_GetTicks()-copy_retry_at)>=0) {
        copy_job=copy_wanted; atomic_store(&copy_result,COPY_RUNNING);
        copy_thread=SDL_CreateThread(copy_client,"Track copy request",NULL);
        if(!copy_thread) atomic_store(&copy_result,COPY_IDLE);
    }
    return 0;
}
