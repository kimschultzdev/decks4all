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
#include <netinet/in.h>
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

static SDL_Thread *copy_thread;
static SDL_mutex *copy_lock;
static atomic_int copy_stop;
static int copy_host;
static char copy_cache[1024];
static char copy_ready[1024];
static int copy_ready_deck;
static unsigned copy_serial;
static struct sockaddr_in copy_peer;
static CopyRequest copy_out;

/* Implemented by link.c so the transfer validates the client's current
 * per-client library revision before reading a host path. */
extern const char *link_remote_copy_path(int slot, int index, unsigned revision);

static int send_all(CopySocket s, const void *buf, size_t n) {
    const char *p=buf;
    while(n) {
        int k=(int)send(s,p,n>16384?16384:n,0);
        if(k<=0) return 0;
        p+=k; n-=k;
    }
    return 1;
}
static int recv_all(CopySocket s, void *buf, size_t n) {
    char *p=buf;
    while(n) {
        int k=(int)recv(s,p,n>16384?16384:n,0);
        if(k<=0) return 0;
        p+=k; n-=k;
    }
    return 1;
}
static CopySocket tcp_connect(const struct sockaddr_in *peer) {
    for(int attempt=0;attempt<20;attempt++) {
        CopySocket s=socket(AF_INET,SOCK_STREAM,0);
        if(s==COPY_CLOSED) return COPY_CLOSED;
        struct sockaddr_in a=*peer; a.sin_port=htons(COPY_PORT);
        if(connect(s,(struct sockaddr *)&a,sizeof a)==0) {
            struct timeval tv={2,0}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(const char *)&tv,sizeof tv);
            return s;
        }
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
    int ok=recv_all(s,&q,sizeof q);
    if(!ok || q.magic!=htonl(COPY_MAGIC)) return 1;
    const char *path=NULL;
    for(int tries=0;tries<20 && !path;tries++) {
        path=ok && q.magic==htonl(COPY_MAGIC) ? link_remote_copy_path(ntohl(q.slot),ntohl(q.index),ntohl(q.revision)) : NULL;
        if(!path) SDL_Delay(50);
    }
    struct stat st={0};
    char ext[32]={0};
    if(path && stat(path,&st)==0 && S_ISREG(st.st_mode) && ext_for(path,ext,sizeof ext)) {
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
static int copy_client(void *unused) {
    (void)unused;
    CopySocket s=tcp_connect(&copy_peer);
    if(s==COPY_CLOSED) return 0;
    if(!send_all(s,&copy_out,sizeof copy_out)) { copy_close(s); return 0; }
    CopyReply r;
    if(!recv_all(s,&r,sizeof r) || ntohl(r.magic)!=COPY_REPLY || ntohl(r.status)) { copy_close(s); return 0; }
    uint64_t size=((uint64_t)ntohl(r.size_hi)<<32)|ntohl(r.size_lo);
    if(!size || size>(uint64_t)2*1024*1024*1024) { copy_close(s); return 0; }
    char dir[1024],part[1200],final[1200];
    snprintf(dir,sizeof dir,"%s/remote",copy_cache); plat_mkdir(dir);
    unsigned serial=++copy_serial;
    snprintf(part,sizeof part,"%s/.track-%u.part",dir,serial);
    snprintf(final,sizeof final,"%s/track-%u.%.*s",dir,serial,(int)sizeof r.name,r.name);
    FILE *f=fopen(part,"wb");
    if(!f) { copy_close(s); return 0; }
    char buf[16384]; uint64_t left=size; int good=1;
    while(left) {
        size_t want=left>sizeof buf?sizeof buf:(size_t)left;
        if(!recv_all(s,buf,want) || fwrite(buf,1,want,f)!=want) { good=0; break; }
        left-=want;
    }
    fclose(f); copy_close(s);
    if(!good || left || rename(part,final)!=0) { remove(part); return 0; }
    /* The request deck is stored before this worker starts. The main thread
     * only consumes this publication, so the short-lived copy path does not
     * hold an SDL mutex across file I/O. */
    snprintf(copy_ready,sizeof copy_ready,"%s",final);
    return 0;
}
void remote_copy_start(int host) {
#ifdef _WIN32
    static int winsock_ready;
    if (!winsock_ready) { WSADATA w; winsock_ready = WSAStartup(MAKEWORD(2,2), &w) == 0; }
#else
    signal(SIGPIPE,SIG_IGN);
#endif
    copy_host=host; copy_ready[0]=0; copy_ready_deck=0;
    copy_lock=SDL_CreateMutex(); atomic_store(&copy_stop,0);
    if(!copy_lock) return;
    if(host) copy_thread=SDL_CreateThread(copy_server,"Track copy",NULL);
}
void remote_copy_stop(void) {
    atomic_store(&copy_stop,1);
    if(copy_thread) SDL_WaitThread(copy_thread,NULL);
    copy_thread=NULL;
    if(copy_lock) SDL_DestroyMutex(copy_lock);
    copy_lock=NULL;
    copy_ready[0]=0;
}
void remote_copy_set_cache(const char *cache) { snprintf(copy_cache,sizeof copy_cache,"%s",cache?cache:""); }
void remote_copy_request(const struct sockaddr_in *peer,int slot,int index,unsigned revision,int deck) {
    if(copy_host || !peer || !copy_lock || index<0) return;
    if(copy_thread) return;
    copy_peer=*peer;
    copy_out=(CopyRequest){htonl(COPY_MAGIC),htonl((uint32_t)slot),htonl((uint32_t)index),htonl(revision),htonl((uint32_t)deck)};
    copy_ready_deck=deck;
    /* The request is sent by this one-shot worker; the host validates the
     * index and revision before opening the source file. */
    copy_thread=SDL_CreateThread(copy_client,"Track copy request",NULL);
}
int remote_copy_take(char *path,size_t n,int *deck) {
    if(!copy_lock || !path || !n) return 0;
    SDL_LockMutex(copy_lock);
    int ready=copy_ready[0];
    if(ready) { snprintf(path,n,"%s",copy_ready); if(deck) *deck=copy_ready_deck; copy_ready[0]=0; }
    SDL_UnlockMutex(copy_lock);
    if(ready && copy_thread) { SDL_WaitThread(copy_thread,NULL); copy_thread=NULL; }
    return ready;
}
