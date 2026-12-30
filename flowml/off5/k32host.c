/* k32host < FLOWS.txt : "id,n,f0..f32" per flow, from the first 32 packets, with the kernel's own code */
#include <stdio.h>
#include <stdlib.h>
#include "../include/flowml_eval.h"
int main(int argc,char**argv){ static char l[1<<22]; static struct flowml_off32 o; int N=argc>1?atoi(argv[1]):32; struct flowml_model M; static struct flowml_scratch sc; static s64 ft[FLOWML_MAX_FEATURES]; int hm=0; if(argc>2){ FILE*b=fopen(argv[2],"rb"); if(!b) return 1; fseek(b,0,SEEK_END); long len=ftell(b); rewind(b); void*bl=malloc(len); if(fread(bl,1,len,b)!=(size_t)len) return 1; if(flowml_blob_validate(bl,len)){ fprintf(stderr,"bad blob\n"); return 1; } flowml_model_map(bl,len,&M); hm=1; }
  while(fgets(l,sizeof l,stdin)){ char*f[9]; int k=0; char*p=l; f[k++]=p; while(*p&&k<9){ if(*p=='|'){ *p=0; f[k++]=p+1; } p++; } if(k<8||!*f[6]) continue;
    u32 ring[FLOWML_MAX_PKTS]; int n=0; long pt=0; char*q=f[6]; while(*q&&n<N){ long dt,len; int up; char*e; dt=strtol(q,&e,10); if(*e!=',') break; len=strtol(e+1,&e,10); if(*e!=',') break; up=strtol(e+1,&e,10); long g=n?dt-pt:0; if(g<0) g=0; if(g>0xfffff) g=0xfffff; pt=dt; if(len>0x7ff) len=0x7ff; ring[n++]=FLOWML_REC(up,len,g); q=e; while(*q==' ') q++; }
    if(n<2) continue; if(hm){ u8 c,cf; flowml_features(&M,&sc,ring,n,ft); flowml_predict(&M,ft,&c,&cf); printf("%s|%s|%s|%s|%s,%d,%d,%d\n",f[0],f[1],f[2],f[3],f[5],n,c,cf); continue; } flowml_off32(&o,ring,n); printf("%s|%s|%s|%s|%s,%d",f[0],f[1],f[2],f[3],f[5],n); for(int i=0;i<FLOWML_OFF32_N;i++) printf(",%lld",(long long)o.v[i]); putchar(10); }
  return 0; }
