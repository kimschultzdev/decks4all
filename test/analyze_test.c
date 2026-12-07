/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Analyse tracks from the command line: ./analyze file.mp3 ...  (OD2_BPM_LO=90 for a BPM range) */
#include "../src/od2.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
double now_seconds(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec*1e-9; }
void od2_log(const char*f,...){va_list a;va_start(a,f);vfprintf(stderr,f,a);va_end(a);fputc('\n',stderr);}
void library_note(const char*p,const AnalysisResult*r){(void)p;(void)r;}
Library g_lib; _Atomic int g_loaders;
int main(int argc,char**argv){
  int rate = getenv("RATE") ? atoi(getenv("RATE")) : 44100;
  { extern _Atomic int g_bpm_lo; if (getenv("OD2_BPM_LO")) g_bpm_lo = atoi(getenv("OD2_BPM_LO")); }   /* Settings > BPM range */
  for(int i=1;i<argc;i++){
    double t0=now_seconds();
    Decoder*d=decoder_open(argv[i],rate); if(!d){printf("FAIL open %s\n",argv[i]);continue;}
    Analyzer*a=analyzer_new(rate,NULL); int16_t b[8192]; int n; double tdec=0;
    while((n=decoder_read(d,b,4096))>0) analyzer_feed(a,b,n);
    decoder_close(d); tdec=now_seconds()-t0;
    AnalysisResult r; int ok=analyzer_finish(a,&r);
    double per=60.0/r.bpm; int beats=(int)((r.duration-r.first_beat)/per)+1;
    char t[256],ar[256],k[16]; read_tags(argv[i],t,256,ar,256,k,16);
    printf("%-44.44s %7.3f BPM  beats %4d  first %.4fs  start %.4fs  cue %.4fs  dur %.2fs conf %.2f gain %.2f  [%.2fs]\n",
       t, r.bpm, beats, r.first_beat, r.audio_start, r.default_cue, r.duration, r.confidence, r.wave_gain, now_seconds()-t0);
    if(getenv("KEY")){ char kn[32]; key_name(r.key,kn,32); printf("   KEY %-14s conf %.3f  tag [%s]\n", r.key>=0?kn:"?", r.key_conf, k); }
    if(getenv("LOUD")) printf("   LUFS int %6.2f  loud %6.2f  peak %6.2f dBFS\n", r.lufs, r.lufs_loud, r.peak_db);
    free(r.wave); analyzer_free(a);
  }
}
