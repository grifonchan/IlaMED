/* clicks: each voice of an ILBK song alone, every jump of the output at an event, by cause. clicks file.ilb [secs] [list] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "/mnt/SSD_1Tb/Claude/IlaMED/player/ilb.h"
static Ilb p;
int main(int ac,char**av){
  FILE*f=fopen(av[1],"rb"); static uint8_t b[4000000]; uint32_t n=fread(b,1,sizeof b,f); int secs=ac>2?atoi(av[2]):60, list=ac>3?atoi(av[3]):0;
  if(!ilb_open(&p,b,n)||!ilb_start(&p,0,1,0)) return 1;
  int cnt[6]={0},big[6]={0}; double worst[6]={0}; const char*nm[6]={"taglio da nota nuova","volume su","volume giu'","giunta del loop","fine campione","stop (vol 0)"};
  double last[32]={0}, tsec=0; int lv[32]={0}; int notes=0;
  double g=p.gain/256.0;
  /* loop joins, static: the step at the wrap against the largest step inside the loop */
  long T=0;
  while(tsec<secs){
    int smp_was[32]; const int8_t*sp[32]; uint32_t pos[32]; int vol_was[32];
    for(int t=0;t<p.tracks;t++){sp[t]=p.v[t].smp;pos[t]=p.v[t].pos;vol_was[t]=lv[t];}
    ilb_tick(&p); double dt=100.0/ilb_tick_hz100(&p);
    for(int t=0;t<p.tracks;t++){ IlbVoice*v=&p.v[t]; int vol=(v->vout*v->tvol*p.master)>>12; int cls=-1;
      double cur; uint32_t end=v->llen?v->lstart+v->llen:v->len;
      if(v->smp&&v->pos>=end&&!v->llen) v->smp=0;
      cur=v->smp?v->smp[v->pos]*vol*g:0;
      if(v->trig){notes++;cls=0;}
      else if(vol!=vol_was[t]&&v->smp) cls=vol==0?5:vol>vol_was[t]?1:2;
      double nxt=v->smp?v->smp[v->pos+ (v->pos+1<end)]*vol_was[t]*g:0;
      double j=fabs(cur-last[t]); 
      if(cls==1||cls==2||cls==5) j=fabs((double)v->smp[v->pos]*(vol-vol_was[t])*g);
      if(cls>=0){cnt[cls]++; if(j>600)big[cls]++; if(j>worst[cls])worst[cls]=j; if(list&&j>1000)printf("%.2fs t%d %s %.0f vol %d->%d ins %d\n",tsec,t,nm[cls],j,vol_was[t],vol,v->inst);}
      v->trig=0; lv[t]=vol;
      /* advance */
      if(v->smp){ double step=3546895.0/(v->period>0?v->period:1)*dt, q=v->pos+v->frac/65536.0+step;
        double li=v->pos; if(v->llen){ if(q>=end){ double s1=fabs((double)(v->smp[end-1]-v->smp[v->lstart])), m=0; for(uint32_t i=v->lstart+1;i<end;i++){double e=fabs((double)v->smp[i]-v->smp[i-1]); if(e>m)m=e;} double j2=(s1-m)*vol*g; cnt[3]++; if(j2>600)big[3]++; if(j2>worst[3])worst[3]=j2; while(q>=end)q-=v->llen; } }
        else if(q>=end){ cnt[4]++; double j2=fabs((double)v->smp[end-1])*vol*g; if(j2>600)big[4]++; if(j2>worst[4])worst[4]=j2; if(list&&j2>1500)printf("%.2fs t%d fine %.0f ins %d\n",tsec,t,j2,v->inst); v->smp=0; q=0; }
        v->pos=(uint32_t)q; v->frac=(q-v->pos)*65536; last[t]=v->smp?v->smp[v->pos]*vol*g:0; } else last[t]=0;
    }
    tsec+=dt;
  }
  printf("%s: %d note\n",strrchr(av[1],'/')?strrchr(av[1],'/')+1:av[1],notes);
  for(int i=0;i<6;i++) printf("   %-22s %5d, forti %4d, peggiore %.0f\n",nm[i],cnt[i],big[i],worst[i]);
}
