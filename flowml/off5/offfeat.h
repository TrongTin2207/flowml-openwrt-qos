// Features of one flow when ECM offloads it after N packets: the first N wire packets (CPU path) + the counter series PPE hands to conntrack about once a second
// + the other flows of the same client. Same code on the board (offcls) and in training (offreplay). No DNS, no SNI, no payload, no addresses.
#include <math.h>
#ifndef NM
#define NM 32                                            // packets the model may look at
#endif
#define MAXB 120
static const float AGE[]={0,1,2,3,5,8,12,16,20,30,45,60,90,120,180,240,300,420,600};
#define NAGE (int)(sizeof AGE/sizeof*AGE)
static int cursq;                                        // number of PPE syncs so far
static float L1(double x){ return log1p(x<0?0:x); }
static int cmpf(const void*a,const void*b){ float x=*(float*)a,y=*(float*)b; return (x>y)-(x<y); }
// one wire packet of the CPU phase; returns 1 when packet N has just arrived
static int add_pk(Flow*f,uint32_t dt,int len,int up){ if(f->npk>=NM) return 0; { uint32_t g=f->npk?dt-f->rawdt:0; if(g>0xfffff) g=0xfffff; f->rawdt=dt; dt=f->npk?f->pk[f->npk-1].dt+g:0; } f->pk[f->npk]=(Pk){dt,len,up}; f->npk++; if(up){ f->lpu++; f->lbu+=len; } else { f->lpd++; f->lbd+=len; } chunk(f,f->t0+dt*1e-6,up,len,len<40?len-1:40,1460); return f->npk==NM; }
static void add_tk(Flow*f,float t,uint32_t pu,uint32_t bu,uint32_t pd,uint32_t bd,int sq){ if(f->ntk>=NTICK){ int k=NTICK/2; memmove(f->tk+1,f->tk+k,(f->ntk-k)*sizeof(Tk)); f->ntk-=k-1; } if(f->ntk==f->ctk){ f->ctk=f->ctk?f->ctk*2:8; f->tk=realloc(f->tk,f->ctk*sizeof(Tk)); } f->tk[f->ntk++]=(Tk){t,pu,bu,pd,bd,sq}; }
static int st(float*o,const float*x,int n){ double s=0,q=0,mx=0,ac=0,ji=0; int z=0; float b[MAXB]; for(int i=0;i<n;i++){ s+=x[i]; if(x[i]>mx) mx=x[i]; z+=x[i]==0; b[i]=x[i]; } double mu=s/n; for(int i=0;i<n;i++){ q+=(x[i]-mu)*(x[i]-mu); if(i){ ac+=(x[i]-mu)*(x[i-1]-mu); ji+=fabs(x[i]-x[i-1]); } }
  qsort(b,n,4,cmpf); int tp=n/5>1?n/5:1; double t=0; for(int i=0;i<tp;i++) t+=b[n-1-i]; int k=0; double d=mu>1e-6?mu:1e-6; o[k++]=L1(mu); o[k++]=sqrt(q/n)/d; o[k++]=mx/d; o[k++]=L1(mx); o[k++]=L1(b[n/2]); o[k++]=(float)z/n; o[k++]=t/(s>1?s:1); o[k++]=q>1e-6?ac/q:0; o[k++]=n>1?ji/(n-1)/d:0; return k; }
// request/response structure of the CPU phase
static int objs(Flow*f,float*o){ float ob[NM+1],rs[NM+1],gp[NM+1]; int n=0,nr=0,ng=0,ack=0,nd=0; double tot=0,rm=0,r2=0,lt=-1,du=0,dmx=0;
  for(int i=0;i<f->nch&&n<NM&&nr<NM;i++){ Ch*c=&f->ch[i]; if(c->req||!n){ ob[n++]=0; if(c->req){ rs[nr++]=c->req; rm+=c->req; r2+=(double)c->req*c->req; if(lt>=0) gp[ng++]=c->t-lt; lt=c->t; } du=0; } ob[n-1]+=c->dn; du+=c->dur; if(du>dmx) dmx=du; tot+=c->dn; ack+=c->ack; nd+=c->ndn; }
  int nb=0; for(int i=0;i<n;i++) if(ob[i]>2000) ob[nb++]=ob[i]; float r1=nr?rs[0]:0,r_2=nr>1?rs[1]:0,r3=nr>2?rs[2]:0; qsort(ob,nb,4,cmpf); qsort(rs,nr,4,cmpf); qsort(gp,ng,4,cmpf); int k=0;
  o[k++]=nr;o[k++]=nb;o[k++]=nb?L1(ob[nb/2]):0;o[k++]=nb?L1(ob[nb-1]):0;o[k++]=L1(tot/(nr?nr:1));o[k++]=nr?rm/nr:0;o[k++]=nr?sqrt(fmax(r2/nr-(rm/nr)*(rm/nr),0)):0;o[k++]=nr?rs[nr/2]:0;o[k++]=ng?L1(gp[ng/2]):0;o[k++]=ng?L1(gp[ng-1]):0;o[k++]=(float)ack/(nd?nd:1);o[k++]=tot/(nd?nd:1);o[k++]=L1(tot);o[k++]=L1(dmx);
  o[k++]=r1;o[k++]=r_2;o[k++]=r3; return k; }
static int pkts(Flow*f,float*o){ int n=f->npk,k=0,nu=0,full=0,mx=0,big=-1,lu=-1; double rtt=-1,ud=0,dd=0,hb=0,d16=0; float g[NM]; int ng=0; double pd=-1; for(int i=0;i<n;i++){ Pk*p=&f->pk[i]; if(p->up){ nu++; ud+=p->len; lu=i; } else { if(rtt<0) rtt=p->dt; dd+=p->len; if(p->len>mx) mx=p->len; if(p->len>1200){ full++; if(big<0) big=i; } if(pd>=0) g[ng++]=p->dt-pd; pd=p->dt; if(i>=n-16) d16+=p->len; } if(i<12) hb+=p->up?0:p->len; }
  double last=n?f->pk[n-1].dt:0, s16=n>16?last-f->pk[n-17].dt:last; qsort(g,ng,4,cmpf); o[k++]=n; o[k++]=L1(rtt); o[k++]=L1(last); o[k++]=rtt>0?last/rtt:0; o[k++]=n?(float)nu/n:0; o[k++]=L1(ud); o[k++]=L1(dd); o[k++]=mx; o[k++]=full; o[k++]=big; o[k++]=big>=0?L1(f->pk[big].dt):-1; o[k++]=ng?L1(g[ng/2]):-1; o[k++]=ng?L1(g[ng-1]):-1; o[k++]=L1(d16/(s16+100)*1e6); o[k++]=L1(hb); o[k++]=n-1-lu; return k; }
// shape of the counter series: packet sizes and ACK ratio of each busy sync, regularity of the bursts, start against steady state
static int dist(float*a,int n,float*o){ if(!n){ for(int i=0;i<5;i++) o[i]=-1; return 5; } double s=0,q=0; for(int i=0;i<n;i++) s+=a[i]; s/=n; for(int i=0;i<n;i++) q+=(a[i]-s)*(a[i]-s); qsort(a,n,4,cmpf); o[0]=a[0]; o[1]=a[n/2]; o[2]=a[n-1]; o[3]=sqrt(q/n); o[4]=a[n/4]; return 5; }
static int shape(float B[4][MAXB],int n,float*o){ int k=0,m=0; float a[MAXB],b[MAXB],c[MAXB],d[MAXB]; for(int i=0;i<n;i++) if(B[3][i]>1e4&&B[2][i]>0){ a[m]=B[3][i]/B[2][i]; b[m]=B[0][i]/B[2][i]; c[m]=B[0][i]>0?B[1][i]/B[0][i]:0; d[m]=L1(B[3][i]); m++; } o[k++]=m; k+=dist(a,m,o+k); k+=dist(b,m,o+k); k+=dist(c,m,o+k); k+=dist(d,m,o+k);
  double mu=0,v=0; for(int i=0;i<n;i++) mu+=sqrt(B[3][i]); mu/=n; for(int i=0;i<n;i++) v+=(sqrt(B[3][i])-mu)*(sqrt(B[3][i])-mu); double bst=0; int bl=0; for(int l=2;l<=12&&l<n/2;l++){ double s=0; for(int i=l;i<n;i++) s+=(sqrt(B[3][i])-mu)*(sqrt(B[3][i-l])-mu); s/=v+1; if(s>bst){ bst=s; bl=l; } } o[k++]=bst; o[k++]=bl;
  double e=0,t=0,l=0; int h=0,full=0; for(int i=0;i<n;i++){ t+=B[3][i]; if(i<3) e+=B[3][i]; if(i>=n-10&&i>=3) l+=B[3][i]; } double s=0; for(int i=0;i<n;i++){ s+=B[3][i]; if(s<.5*t) h=i; if(B[2][i]>50&&B[3][i]/B[2][i]>1380) full++; } o[k++]=e/(t>1?t:1); o[k++]=l/(t>1?t:1); o[k++]=(float)h/n; o[k++]=(float)full/(m?m:1); return k; }
static int feats(Flow*f,double now,float*o){
  int k=0,n; static float B[4][MAXB]; double T=now-f->t0; int s0=f->tk[0].sq, nb=f->tk[f->ntk-1].sq; if(cursq>nb) nb=cursq; nb=nb-s0+1; int off=nb>MAXB?nb-MAXB:0; n=nb-off; for(int c=0;c<4;c++) memset(B[c],0,sizeof(float)*n); uint32_t p[4]={0};
  for(int i=0;i<f->ntk;i++){ uint32_t v[4]={f->tk[i].pu,f->tk[i].bu,f->tk[i].pd,f->tk[i].bd}; int j=f->tk[i].sq-s0-off; if(j>=n) j=n-1; if(j>=0) for(int c=0;c<4;c++) B[c][j]+=(float)v[c]-p[c]; memcpy(p,v,16); }
  double PU=p[0],BU=p[1],PD=p[2],BD=p[3];
  o[k++]=T; o[k++]=n; o[k++]=0; o[k++]=0; o[k++]=0; o[k++]=0; /* were protocol and port flags: not allowed */ o[k++]=L1(PU);o[k++]=L1(BU);o[k++]=L1(PD);o[k++]=L1(BD); o[k++]=BU/(PU>1?PU:1); o[k++]=BD/(PD>1?PD:1); o[k++]=BU/(BU+BD>1?BU+BD:1); o[k++]=PU/(PU+PD>1?PU+PD:1); o[k++]=L1(BD/(T>.05?T:.05));
  int W[3]={n,5,15}; for(int w=0;w<3;w++){ int m=W[w]<n?W[w]:n; for(int c=0;c<4;c++) k+=st(o+k,B[c]+n-m,m); double a=0,b=0,c2=0,d=0; for(int i=n-m;i<n;i++){ a+=B[0][i];b+=B[1][i];c2+=B[2][i];d+=B[3][i]; } o[k++]=b/(a>1?a:1); o[k++]=d/(c2>1?c2:1); o[k++]=b/(b+d>1?b+d:1); }
  // download bursts: active syncs (>20 kB) separated by at least one quiet sync
  double bs=0,bmx=0,b2=0,gap=0,gmx=0,g2=0,first=0,last=0,cur=0; int nbu=0,lastend=-1,run=0,rmx=0,ng=0; for(int i=0;i<=n;i++){ int on=i<n&&B[3][i]>2e4; if(on){ if(!cur&&lastend>=0){ double g=i-lastend; gap+=g;g2+=g*g;ng++; if(g>gmx)gmx=g; } cur+=B[3][i]; run++; } else if(cur){ if(!nbu) first=cur; last=cur; nbu++; bs+=cur;b2+=cur*cur; if(cur>bmx)bmx=cur; if(run>rmx)rmx=run; cur=0;run=0;lastend=i; } }
  double mb=nbu?bs/nbu:0; o[k++]=nbu; o[k++]=nbu/(T>1?T:1)*60; o[k++]=L1(mb); o[k++]=mb?sqrt(fmax(b2/nbu-mb*mb,0))/mb:0; o[k++]=L1(bmx); o[k++]=L1(first); o[k++]=L1(last); o[k++]=ng?gap/ng:-1; o[k++]=ng?sqrt(fmax(g2/ng-(gap/ng)*(gap/ng),0)):-1; o[k++]=gmx; o[k++]=rmx; o[k++]=lastend<0?-1:n-lastend;
  // uplink bytes beyond plain ACKs (requests) per sync, and the download that came with them
  int rq=0,r1=0; double rb=0,rd=0; for(int i=0;i<n;i++){ double e=B[1][i]-60.0*B[0][i]; if(e>150){ rq++,rb+=e; if(e<3000) r1++; rd+=B[3][i]; } } o[k++]=rq; o[k++]=(float)rq/n; o[k++]=L1(rq?rb/rq:0); o[k++]=L1(rb?BD/rb:0); o[k++]=rq?(float)r1/rq:0; o[k++]=rd/(BD>1?BD:1);
  // same client: flows active during the last 30 s
  int act=0,hv=0,s24=0,nnew=0; double dev=0,g24=0,mxo=0,all24=0,own=0; uint32_t m24=htonl(0xffffff00u); for(int h=0;h<HB;h++) for(Flow*g=H[h];g;g=g->next){ if(g->cip!=f->cip||g->gone||!g->ntk) continue; Tk*e=&g->tk[g->ntk-1]; if(g!=f&&now-g->t0-e->t>30) continue; double r=0, cut=now-5-g->t0; int i=g->ntk-1; while(i>=0&&g->tk[i].t>cut) i--; r=(e->bd+(double)e->bu)-(i>=0?g->tk[i].bd+(double)g->tk[i].bu:0);
    int sm=(g->rip&m24)==(f->rip&m24); if(sm) all24+=e->bd; if(now-g->t0<10) nnew++; if(g==f){ own=r; continue; } if(r>0) act++; if(r>2e5) hv++; dev+=r; if(r>mxo) mxo=r; if(sm){ s24++; g24+=r; } }
  o[k++]=act;o[k++]=hv;o[k++]=0;o[k++]=nnew;o[k++]=L1(dev);o[k++]=L1(mxo);o[k++]=own/(own+dev>1?own+dev:1);o[k++]=0;o[k++]=0;o[k++]=0; /* were same-/24-server sums: not allowed */
  k+=shape(B,n,o+k); k+=objs(f,o+k); k+=pkts(f,o+k); return k; }
// when to look again: at packet N, then at the first sync with new traffic at or after each age mark
static int due(Flow*f,double now){ double T=now-f->t0; if(f->neval<NAGE&&T>=AGE[f->neval]){ while(f->neval<NAGE&&T>=AGE[f->neval]) f->neval++; return 1; } return 0; }
