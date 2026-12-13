/* text -> ilmd: T tracks bpm100 tpl rows | I n file rate ls ll name | C row trk note ins vol cmd arg cmd2 arg2 */
#include "song.h"
#include "fmt_ilamed.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int c,char**v){ FILE*f=fopen(v[1],"r"); char l[600]; Song*s=song_new(); int rows=0,i;
 while(fgets(l,600,f)){ 
  if(*l=='T'){int t,b,p;sscanf(l+1,"%d%d%d%d",&t,&b,&p,&rows);song_set_tracks(s,t);s->bpm=b/100;s->bpm_frac=b%100;s->tpl=p; { int nb=(rows+63)/64; s->blocks[0]&&0; while(s->num_blocks<nb) song_add_block(s,64); s->seq_len=nb; for(i=0;i<nb;i++){s->seq[i]=i; if(s->blocks[i]->rows!=64) {fprintf(stderr,"rows\n");return 1;}}
    if(rows%64) {Cell*x=block_cell(s->blocks[nb-1],rows%64-1,0); x->cmd2=0x0F;x->arg2=0;} } }
  else if(*l=='I'){int n,r,ls,ll;char fn[300],nm[64];sscanf(l+1,"%d%299s%d%d%d%63s",&n,fn,&r,&ls,&ll,nm);Instrument*in=&s->instr[n];FILE*g=fopen(fn,"rb");int8_t b[200000];int k=fread(b,1,200000,g);fclose(g);
    in->type=INST_SAMPLE;in->volume=64;strcpy(in->name,nm);in->smp.data=malloc(k*2);in->smp.length=k;in->smp.bits=8;in->smp.base_rate=r;in->smp.loop_start=ls;in->smp.loop_len=ll;for(i=0;i<k;i++)in->smp.data[i]=b[i]*256;}
  else if(*l=='C'){int r,t,n,i2,vo,a,b,c2,d;sscanf(l+1,"%d%d%d%d%d%d%d%d%d",&r,&t,&n,&i2,&vo,&a,&b,&c2,&d);Cell*x=block_cell(s->blocks[r/64],r%64,t);x->note=n;x->instr=i2;x->vol=vo<0?0:vo+1;x->cmd=a;x->arg=b;if(c2||d){x->cmd2=c2;x->arg2=d;}}
 } return !ilmd_save(s,v[2]); }
