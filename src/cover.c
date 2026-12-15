/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bounded JPEG/PNG album thumbnails. Only the local file reader decodes
 * images. A peer can supply a fixed-size RGB565 thumbnail, never a JPEG. */
#include "od2.h"
#include "m4a.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_IMPLEMENTATION
#include "../third_party/stb_image.h"

enum { LIMIT=8*1024*1024 };
static unsigned big(const unsigned char *p) {
    return (unsigned)p[0]<<24 | (unsigned)p[1]<<16 | (unsigned)p[2]<<8 | p[3];
}
static unsigned safe28(const unsigned char *p) {
    return (p[0]&127)<<21 | (p[1]&127)<<14 | (p[2]&127)<<7 | (p[3]&127);
}

static int thumbnail(CoverArt *out,const unsigned char *p,int size) {
    int w,h,n;
    if (!stbi_info_from_memory(p,size,&w,&h,&n) || w<=0 || h<=0 || (int64_t)w*h>9600000) return 0;
    unsigned char *pixels=stbi_load_from_memory(p,size,&w,&h,&n,3);
    if (!pixels) return 0;
    int edge=w<h?w:h, x0=(w-edge)/2, y0=(h-edge)/2;
    /* Area sampling for a centered square, including small original images. */
    for (int y=0;y<COVER_SIDE;y++) for (int x=0;x<COVER_SIDE;x++) {
        int r=0,g=0,b=0,count=0;
        int xa=x0+x*edge/COVER_SIDE,xb=x0+(x+1)*edge/COVER_SIDE;
        int ya=y0+y*edge/COVER_SIDE,yb=y0+(y+1)*edge/COVER_SIDE;
        if (xa==xb) xb++;
        if (ya==yb) yb++;
        for (int j=ya;j<yb;j++) for (int i=xa;i<xb;i++) {
            const unsigned char *s=pixels+3*(j*w+i);
            r+=s[0];g+=s[1];b+=s[2];count++;
        }
        out->pixels[y*COVER_SIDE+x]=((r/count>>3)<<11)|((g/count>>2)<<5)|(b/count>>3);
    }
    stbi_image_free(pixels);
    out->valid=1;
    return 1;
}

static int picture(CoverArt *out,FILE *f,unsigned length) {
    if (!length || length>LIMIT) return 0;
    unsigned char *buf=malloc(length);
    if (!buf) return 0;
    int ok=fread(buf,1,length,f)==length && thumbnail(out,buf,length);
    free(buf);
    return ok;
}
static int id3_cover(CoverArt *out,FILE *f) {
    unsigned char h[10];
    if (fread(h,1,10,f)!=10 || memcmp(h,"ID3",3) || (h[3]!=3 && h[3]!=4)) return 0;
    int v4=h[3]==4;
    unsigned remaining=safe28(h+6);
    if (remaining>LIMIT) return 0;
    if (h[5]&64) {
        if (remaining<4 || fread(h,1,4,f)!=4) return 0;
        unsigned skip=v4?safe28(h)-4:big(h);
        if (skip>remaining-4 || fseek(f,skip,SEEK_CUR)) return 0;
        remaining-=4+skip;
    }
    while (remaining>=10 && fread(h,1,10,f)==10 && h[0]) {
        unsigned length=v4?safe28(h+4):big(h+4);
        if (!length || length>remaining-10) return 0;
        remaining-=length+10;
        if (memcmp(h,"APIC",4) || length<5) {
            if (fseek(f,length,SEEK_CUR)) return 0;
            continue;
        }
        unsigned char *buf=malloc(length);
        if (!buf) return 0;
        if (fread(buf,1,length,f)!=length) { free(buf); return 0; }
        unsigned i=1;
        while (i<length && buf[i]) i++;
        i+=2; /* MIME terminator and picture type */
        unsigned step=(buf[0]==1 || buf[0]==2)?2:1;
        while (i+step<=length && (buf[i] || (step==2 && buf[i+1]))) i+=step;
        i+=step;
        int ok=i<length && thumbnail(out,buf+i,length-i);
        free(buf);
        if (ok) return 1;
    }
    return 0;
}
static int flac_cover(CoverArt *out,FILE *f) {
    unsigned char h[4];
    while (fread(h,1,4,f)==4 && ftell(f)<=LIMIT*2) {
        unsigned size=big(h)&0xffffff;
        int last=h[0]&128;
        if ((h[0]&127)==6) {
            if (size<32 || size>LIMIT || fseek(f,4,SEEK_CUR)) return 0;
            size-=4;
            for (int i=0;i<2;i++) {
                if (size<4 || fread(h,1,4,f)!=4) return 0;
                unsigned n=big(h);
                if (n>size-4 || fseek(f,n,SEEK_CUR)) return 0;
                size-=4+n;
            }
            if (size<20 || fseek(f,16,SEEK_CUR) || fread(h,1,4,f)!=4 || big(h)>size-20) return 0;
            return picture(out,f,big(h));
        }
        if (last || fseek(f,size,SEEK_CUR)) break;
    }
    return 0;
}
static int embedded(CoverArt *out,FILE *f) {
    unsigned char h[12];
    if (m4a_is_mp4(f)) {                       /* M4A: moov/udta/meta/ilst/covr */
        unsigned length; unsigned char *buf=m4a_cover(f,&length,LIMIT);
        int ok=buf && thumbnail(out,buf,(int)length);
        free(buf);
        return ok;
    }
    if (fread(h,1,4,f)!=4) return 0;
    if (!memcmp(h,"fLaC",4)) return flac_cover(out,f);
    if (!memcmp(h,"ID3",3)) { rewind(f);return id3_cover(out,f); }
    int riff=!memcmp(h,"RIFF",4);
    if ((!riff && memcmp(h,"FORM",4)) || fseek(f,12,SEEK_SET)) return 0;
    for (int i=0;i<512 && fread(h,1,8,f)==8;i++) {
        if (!memcmp(h,"ID3 ",4) || !memcmp(h,"id3 ",4)) return id3_cover(out,f);
        unsigned size=riff?SDL_Swap32(big(h+4)):big(h+4);
        if (size>0x7ffffffe || fseek(f,size+(size&1),SEEK_CUR)) return 0;
    }
    return 0;
}

void cover_load(CoverArt *out,const char *path) {
    out->valid=0;
    FILE *f=fopen(path,"rb");
    if (f) { int ok=embedded(out,f); fclose(f); if (ok) return; }
    const char *slash=strrchr(path,'/'), *back=strrchr(path,'\\');
    if (back && (!slash || back>slash)) slash=back;
    const char *base=slash?slash+1:path,*dot=strrchr(base,'.');
    const char *names[]={".jpg",".png",".jpeg","cover.jpg","cover.png","cover.jpeg",
                         "folder.jpg","folder.png","front.jpg","Cover.jpg","Folder.jpg"};
    for (unsigned i=0;i<sizeof names/sizeof *names;i++) {
        char file[1100];
        int prefix=names[i][0]=='.'?(int)((dot?dot:path+strlen(path))-path):(int)(base-path);
        if (snprintf(file,sizeof file,"%.*s%s",prefix,path,names[i])>=sizeof file) continue;
        f=fopen(file,"rb");
        if (!f) continue;
        long len=fseek(f,0,SEEK_END)?-1:ftell(f);
        rewind(f);
        int ok=len>0 && len<=LIMIT && picture(out,f,(unsigned)len);
        fclose(f);
        if (ok) return;
    }
}
