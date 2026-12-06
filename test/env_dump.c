/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
#include "../src/od2.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <stdarg.h>
double now_seconds(void){return 0;} void od2_log(const char*f,...){(void)f;}
void library_note(const char*p,const AnalysisResult*r){(void)p;(void)r;} Library g_lib; _Atomic int g_loaders;
int main(int c,char**v){ double from=atof(v[2]), to=atof(v[3]); int rate=44100;
  Decoder*d=decoder_open(v[1],rate); int16_t b[8192]; int n; long f=0;
  double a1=0,lp1=0,lp2=0; int cnt=0; double sumf=0,suml=0;
  double w=2*M_PI*120/rate, al=exp(-w);  /* simple 2x one-pole for a rough low band */
  while((n=decoder_read(d,b,4096))>0){ for(int i=0;i<n;i++,f++){ double x=(b[2*i]+b[2*i+1])/65536.0;
      lp1 = lp1*al + x*(1-al); lp2 = lp2*al + lp1*(1-al);
      double t=(double)f/rate; if(t<from||t>to) continue;
      sumf+=fabs(x); suml+=fabs(lp2); if(++cnt==44){ printf("%.4f  full %.4f  low %.4f  %s\n", t, sumf/44, suml/44, ""); sumf=suml=0;cnt=0;} }
    if((double)f/rate>to) break; }
}
