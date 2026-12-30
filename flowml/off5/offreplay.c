// offreplay: replay converted logs (train/off_conv.py) in time order through the board code. usage: offreplay [MODEL] < log > rows   first line: "SYNC t t t ..."; flow lines as offlog, counters only at syncs
// row: id,T,total bytes,bytes so far,features... (or probability with MODEL)
#include "offtap.h"
#include "offfeat.h"
#include "model1.h"
typedef struct { Flow f; Tk*all; Pk pk[NM]; int n,i,np,ip; char id[96]; } R;
static int cr(const void*a,const void*b){ double x=((R*)a)->f.t0,y=((R*)b)->f.t0; return (x>y)-(x<y); }
typedef struct { double t; int r; } Ev; static int ce(const void*a,const void*b){ double x=((Ev*)a)->t,y=((Ev*)b)->t; return (x>y)-(x<y); }
static float o[512]; static void out(R*x,double now){ Flow*f=&x->f; int k=feats(f,now,o); Tk*l=&x->all[x->n-1],*e=&f->tk[f->ntk-1]; printf("%s,%.3f,%u,%u",x->id,now-f->t0,l->bu+l->bd,e->bu+e->bd); if(M){ if(k!=M->nfeat) exit(3); printf(",%.5f\n",predict(o)); } else { for(int j=0;j<k;j++) printf(",%.9g",o[j]); putchar('\n'); } }
static void feed(R*x,double upto){ Flow*f=&x->f; while(x->ip<x->np&&f->t0+x->pk[x->ip].dt*1e-6<=upto){ Pk*p=&x->pk[x->ip++]; add_pk(f,p->dt,p->len,p->up); } }
int main(int argc,char**argv){ if(argc>1&&model_load(argv[1])) return 1; static char ln[1<<22]; R*r=0; int n=0,cap=0,ns=0,cs=0; double*S=0; if(!fgets(ln,sizeof ln,stdin)) return 0; for(char*s=strtok(ln+4," \n");s;s=strtok(0," \n")){ if(ns==cs){ cs=cs?cs*2:4096; S=realloc(S,cs*8); } S[ns++]=atof(s); }
  while(fgets(ln,sizeof ln,stdin)){ if(n==cap){ cap=cap?cap*2:1024; r=realloc(r,cap*sizeof*r); } R*x=&r[n]; memset(x,0,sizeof*x); char*p=ln,*q[9]={0}; int k=0; while(k<9&&(q[k++]=strsep(&p,"|"))); if(!q[7]) continue;
    x->f.proto=q[0][0]=='T'?6:17; x->f.rip=inet_addr(q[1]); x->f.rp=atoi(q[2]); x->f.cp=atoi(q[3]); x->f.cip=inet_addr(q[4]); x->f.t0=atof(q[5]); snprintf(x->id,96,"%s|%s|%s|%s|%s",q[0],q[1],q[2],q[3],q[5]);
    for(char*s=strtok(q[6]," \n");s&&x->np<NM;s=strtok(0," \n")){ unsigned a,b,c; if(sscanf(s,"%u,%u,%u",&a,&b,&c)==3) x->pk[x->np++]=(Pk){a,b,c&1}; }
    int c=0; for(char*s=strtok(q[7]," \n");s;s=strtok(0," \n")){ if(x->n==c){ c=c?c*2:16; x->all=realloc(x->all,c*sizeof(Tk)); } Tk*t=&x->all[x->n]; if(sscanf(s,"%f,%u,%u,%u,%u",&t->t,&t->pu,&t->bu,&t->pd,&t->bd)==5) x->n++; } if(x->n) n++; }
  qsort(r,n,sizeof*r,cr); Ev*E=malloc((n+ns)*sizeof(Ev)); int ne=0; for(int i=0;i<ns;i++) E[ne++]=(Ev){S[i],-1}; for(int i=0;i<n;i++) if(r[i].np==NM) E[ne++]=(Ev){r[i].f.t0+r[i].pk[NM-1].dt*1e-6+1e-7,i}; qsort(E,ne,sizeof*E,ce); int lo=0,hi=0;
  for(int e=0;e<ne;e++){ double now=E[e].t; while(hi<n&&r[hi].f.t0<=now+1e-3){ Flow*f=&r[hi].f; unsigned h=hsh(f->cip,f->rip,f->cp,f->rp,f->proto)%HB; f->next=H[h]; H[h]=f; hi++; }
    if(E[e].r>=0){ R*x=&r[E[e].r]; if(x->f.gone) continue; feed(x,now); if(!x->f.gone&&x->i<x->n){ Flow*f=&x->f; add_tk(f,now-f->t0,f->lpu,f->lbu,f->lpd,f->lbd,cursq+1); out(x,now); if(!f->neval) f->neval=1; } continue; }
    cursq++; for(int i=lo;i<hi;i++){ R*x=&r[i]; if(x->f.gone) continue; feed(x,now); int nw=0; while(x->i<x->n&&x->f.t0+x->all[x->i].t<=now+.02){ Tk*t=&x->all[x->i++]; add_tk(&x->f,t->t,t->pu,t->bu,t->pd,t->bd,cursq); nw=1; } x->f.lab=nw; }
    for(int i=lo;i<hi;i++){ R*x=&r[i]; Flow*f=&x->f; if(f->gone) continue; if(f->lab&&due(f,now)) out(x,now);
      if(x->i==x->n&&now-f->t0-x->all[x->n-1].t>35){ f->gone=1; for(Flow**q=&H[hsh(f->cip,f->rip,f->cp,f->rp,f->proto)%HB];*q;q=&(*q)->next) if(*q==f){ *q=f->next; break; } free(f->tk); free(x->all); free(f->ch); f->tk=0; } }
    while(lo<hi&&r[lo].f.gone) lo++; }
  return 0; }
