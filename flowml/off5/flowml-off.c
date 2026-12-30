/*
 * flowml-off: 5-class decisions for flowml_core without packets after offload.
 *
 *   flowml-off MODEL.fcm [-v]
 *
 * The kernel holds a flow on the CPU for 32 packets and sends them here (FALLBACK_REQ, conf_thresh=256): first answer.
 * The flow is then offloaded; PPE hands its counters to conntrack about once a second. One busy flow is asked every 50 ms
 * to find that moment, then all flows are read in one dump and the model runs again at fixed ages (AGE in offfeat.h).
 * A new class goes back with SET_CLASS: only the priority changes, no packets are brought back.
 */
#define NPK 32
#include "offtap.h"
#include "offfeat.h"
#include "model5.h"
#include "../user/nl.h"
#include <sys/resource.h>
#define POLL .05
#define SYNC 1.055
#define EARLY .95
static volatile int stop; static void onsig(int s){ stop=1; }
static struct nlg rq,ev; static struct flowml_stats kst; static int map[NC],verb,nsyn; static long nreq,ndec,nrel,nerr,ndump; static double us,usmax; static float x[512];
static const char*CN[NC]={"Other","Game","RTVideo","VStream","Voice"};
static FILE*rf; static long rfn,nkeep; static int rall; /* -R FILE: rows of every flow, -r FILE: not ports 80/443 */
static double mono(void){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1e6+t.tv_nsec/1e3; }
static int cb_stats(int c,struct nlattr**tb,void*a){ if(tb[FLOWML_A_STATS]&&nla_len_(tb[FLOWML_A_STATS])>=(int)sizeof kst) memcpy(&kst,nla_data_(tb[FLOWML_A_STATS]),sizeof kst); return 0; }
static int remap(void){ int n=0; nlg_begin(&rq,rq.family,FLOWML_CMD_GET_STATS,0); if(nlg_call(&rq,cb_stats,0)) return -1; for(int i=0;i<NC;i++){ map[i]=-1; for(int j=0;j<kst.n_class;j++) if(!strncmp(CN[i],kst.cls[j].name,12)) map[i]=j,n++; } return n; }
static void drop(Flow*f){ for(Flow**q=&H[hsh(f->cip,f->rip,f->cp,f->rp,f->proto)%HB];*q;q=&(*q)->next) if(*q==f){ *q=f->next; break; } free(f->tk); free(f->ch); free(f); nflows--; }
static Flow*sen;
/* the flow of a kernel record; a new flowml id on the same addresses is a new connection */
static Flow*lookup(const struct flowml_flow_info*i,double now){ uint32_t c,r; if(i->l3!=4||!i->up_is_orig) return 0; memcpy(&c,i->o_src,4); memcpy(&r,i->o_dst,4); uint16_t cp=ntohs(i->o_sport),rp=ntohs(i->o_dport);
  Flow*f=get(c,r,cp,rp,i->proto,0,now); if(f&&f->fid!=i->fid){ if(f==sen) sen=0; drop(f); f=0; } if(!f){ f=get(c,r,cp,rp,i->proto,1,now); if(!f) return 0; f->fid=i->fid; f->t0=now-i->age_ms*1e-3; f->ctid=i->ct_id; f->cls=255; } return f; }
/* -r FILE: what the model sees, for later training (sizes, times, counters; no payload); stops at 40 MB */
static void row(Flow*f,double T,int k){ if(!rf||rfn>40000000) return; char b[16],d[16]; inet_ntop(AF_INET,&f->cip,d,16); inet_ntop(AF_INET,&f->rip,b,16); rfn+=fprintf(rf,"%s|%s|%d|%s|%d|%u,%.2f",f->proto==6?"TCP":"UDP",d,f->cp,b,f->rp,f->fid,T); for(int i=0;i<k;i++) rfn+=fprintf(rf,",%.6g",x[i]); fputc(10,rf); }
static int feats5(Flow*f,double now){ int k=feats(f,now,x); if(f->mid) for(int i=187;i<k;i++) x[i]=-1; return k; }
/* per: a look again at a fixed age (not the first answer). Its result is taken only when it reaches the kernel's accept
 * threshold; otherwise the class the flow has stands. */
static long nheld;
static void decide(Flow*f,double now,int per){ double a=mono(),T=now-f->t0; float p[NC]; int k=feats5(f,now); if(k!=M->nfeat){ fprintf(stderr,"feature count %d != %d\n",k,M->nfeat); exit(1); } f->lastev=now; row(f,T,k); int c=predict5(x,T>=1.5,p); a=mono()-a; us+=a; if(a>usmax) usmax=a; ndec++;
  if(map[c]<0) return; int was=f->cls;
  if(per&&was!=255&&(int)(p[c]*255)<(int)kst.params.accept_thresh){ nheld++; if(verb&&verb++<200000){ char b[16],d[16]; inet_ntop(AF_INET,&f->cip,d,16); inet_ntop(AF_INET,&f->rip,b,16); Tk*e=&f->tk[f->ntk-1]; printf("%.3f H %u %s %s:%u %s:%u age %.2f %s %.2f was %s bytes %u\n",now,f->fid,f->proto==6?"tcp":"udp",d,f->cp,b,f->rp,T,CN[c],p[c],CN[was],e->bu+e->bd); } return; }
  nlg_begin(&rq,rq.family,FLOWML_CMD_SET_CLASS,0); nlg_put(&rq,FLOWML_A_KEY,f->key,FLOWML_KEY_LEN); nlg_put_u32(&rq,FLOWML_A_FID,f->fid); nlg_put_u16(&rq,FLOWML_A_SEQ,f->seq); nlg_put_u8(&rq,FLOWML_A_CLS,map[c]); nlg_put_u8(&rq,FLOWML_A_CONF,p[c]*255); int r=nlg_call(&rq,0,0);
  if(r==-ESTALE) f->neval--; /* kernel was changing the rule at that moment: ask again at the next sync */ if(r&&r!=-ENOENT&&r!=-ESTALE) nerr++; if(!r){ if(was!=255&&was!=c) nrel++; f->cls=c; }
  if(verb&&verb++<200000){ char b[16],d[16]; inet_ntop(AF_INET,&f->cip,d,16); inet_ntop(AF_INET,&f->rip,b,16); Tk*e=&f->tk[f->ntk-1]; printf("%.3f D %u %s %s:%u %s:%u age %.2f %s %.2f was %s bytes %u%s\n",now,f->fid,f->proto==6?"tcp":"udp",d,f->cp,b,f->rp,T,CN[c],p[c],was==255?"-":CN[was],e->bu+e->bd,r?" REFUSED":""); } }
static void baseline(Flow*f,const struct flowml_flow_info*i,int ncap,const uint32_t*s){ if(f->hasbase) return; f->hasbase=1; if(i->pkts[0]+i->pkts[1]<=(unsigned)ncap+8) return; /* started before flowml: count from here */ f->base[0]=i->pkts[0]>s[0]?i->pkts[0]-s[0]:0; f->base[1]=i->bytes[0]>s[1]?i->bytes[0]-s[1]:0; f->base[2]=i->pkts[1]>s[2]?i->pkts[1]-s[2]:0; f->base[3]=i->bytes[1]>s[3]?i->bytes[1]-s[3]:0; }
static long nker; static int cb_req(int cmd,struct nlattr**tb,void*arg){ if((cmd!=FLOWML_EV_FALLBACK_REQ&&cmd!=FLOWML_EV_RING)||!tb[FLOWML_A_FLOW]||!tb[FLOWML_A_KEY]||!tb[FLOWML_A_SEQ]||!tb[FLOWML_A_RING]||nla_len_(tb[FLOWML_A_KEY])<FLOWML_KEY_LEN||nla_len_(tb[FLOWML_A_FLOW])<(int)sizeof(struct flowml_flow_info)) return 0;
  const struct flowml_flow_info*i=nla_data_(tb[FLOWML_A_FLOW]); const uint32_t*r=nla_data_(tb[FLOWML_A_RING]); int n=nla_len_(tb[FLOWML_A_RING])/4; double now=now_s(); nreq++; static int ver=-1; if(i->model_ver!=ver){ remap(); ver=i->model_ver; } Flow*f=lookup(i,now); if(!f) return 0;
  memcpy(f->key,nla_data_(tb[FLOWML_A_KEY]),40); f->seq=*(uint16_t*)nla_data_(tb[FLOWML_A_SEQ]); f->req=1; f->seen=now;
  if(!f->npk){ uint32_t dt=0,s[4]={0}; int old=i->pkts[0]+i->pkts[1]>(unsigned)n+8; if(old){ f->mid=1; /* running before this program: count from here, first packets unknown */ f->ntk=0; f->neval=0; f->hasbase=0; uint32_t d=0; for(int j=1;j<n;j++) d+=FLOWML_REC_IAT(r[j]); f->t0=now-d*1e-6; } for(int j=0;j<n&&j<NM;j++){ if(j) dt+=FLOWML_REC_IAT(r[j]); int u=FLOWML_REC_DIR(r[j]),l=FLOWML_REC_SIZE(r[j]); add_pk(f,dt,l,u); s[u?0:2]++; s[u?1:3]+=l; } if(f->hasbase&&f->base[0]+f->base[2]==0&&f->ntk==0) f->hasbase=0; baseline(f,i,n,s); add_tk(f,now-f->t0,f->lpu,f->lbu,f->lpd,f->lbd,cursq+1); }
  if(cmd==FLOWML_EV_RING){ /* the kernel model was sure: its class stands until the counters say more */ nreq--; nker++; f->cls=255; for(int c=0;c<NC;c++) if(map[c]==i->k_cls) f->cls=c; f->lastev=now; if(!f->neval) f->neval=1;
    if(verb&&verb++<200000){ char b[16],d[16]; inet_ntop(AF_INET,&f->cip,d,16); inet_ntop(AF_INET,&f->rip,b,16); printf("%.3f K %u %s %s:%u %s:%u age %.2f %s %.2f was - bytes %u\n",now,f->fid,f->proto==6?"tcp":"udp",d,f->cp,b,f->rp,now-f->t0,f->cls<NC?CN[f->cls]:"?",i->k_conf/255.,f->lbu+f->lbd); } return 0; }
  if(f->mid&&i->cls<kst.n_class&&f->lbu+f->lbd<15000){ /* running before this program and already classified, and less seen than any later look needs: the class it has stands */
    int pc=255; for(int c=0;c<NC;c++) if(map[c]==i->cls) pc=c; if(pc!=255){ nlg_begin(&rq,rq.family,FLOWML_CMD_SET_CLASS,0); nlg_put(&rq,FLOWML_A_KEY,f->key,FLOWML_KEY_LEN); nlg_put_u32(&rq,FLOWML_A_FID,f->fid); nlg_put_u16(&rq,FLOWML_A_SEQ,f->seq); nlg_put_u8(&rq,FLOWML_A_CLS,i->cls); nlg_put_u8(&rq,FLOWML_A_CONF,i->conf); if(!nlg_call(&rq,0,0)){ f->cls=pc; f->lastev=now; nkeep++;
      if(verb&&verb++<200000){ char b[16],d[16]; inet_ntop(AF_INET,&f->cip,d,16); inet_ntop(AF_INET,&f->rip,b,16); printf("%.3f P %u %s %s:%u %s:%u age %.2f %s %.2f was %s bytes %u\n",now,f->fid,f->proto==6?"tcp":"udp",d,f->cp,b,f->rp,now-f->t0,CN[pc],i->conf/255.,CN[pc],f->lbu+f->lbd); } return 0; } } }
  decide(f,now,0); if(!f->neval) f->neval=1; return 0; }
static uint32_t bb,again[16]; static int nagain; static Flow*best; static double tnow;
static int cb_flow(int cmd,struct nlattr**tb,void*arg){ if(!tb[FLOWML_A_FLOW]||nla_len_(tb[FLOWML_A_FLOW])<(int)sizeof(struct flowml_flow_info)) return 0; const struct flowml_flow_info*i=nla_data_(tb[FLOWML_A_FLOW]); if(is_dns(ntohs(i->o_dport))) return 0; Flow*f=lookup(i,tnow); if(!f) return 0; f->miss=0;
  if(i->state==FLOWML_ST_OFFLOADED&&!f->req&&!is_dns(f->rp)&&nagain<16) again[nagain++]=i->fid; /* classified before this program started: 32 packets once, then counters again */
  uint32_t z[4]={0},v[4]={i->pkts[0],i->bytes[0],i->pkts[1],i->bytes[1]}; baseline(f,i,33,z); for(int k=0;k<4;k++) v[k]=v[k]>f->base[k]?v[k]-f->base[k]:0; Tk*e=f->ntk?&f->tk[f->ntk-1]:0; if(e) memcpy(z,&e->pu,16); if(!memcmp(z,v,16)||v[1]<z[1]||v[3]<z[3]) return 0;
  add_tk(f,tnow-f->t0,v[0],v[1],v[2],v[3],cursq); f->spk=1; if(i->state==FLOWML_ST_OFFLOADED&&v[0]+v[2]>NM+40&&v[3]-z[3]>bb){ bb=v[3]-z[3]; best=f; } return 0; }
static double lastsync; static Flow*todo[MAXF];
static void sync_all(double now){ cursq++; ndump++; lastsync=tnow=now; best=0; bb=0; nagain=0; for(int h=0;h<HB;h++) for(Flow*f=H[h];f;f=f->next){ f->spk=0; f->miss++; }
  nlg_begin(&rq,rq.family,FLOWML_CMD_GET_FLOWS,NLM_F_DUMP); if(nlg_send(&rq)||nlg_recv(&rq,rq.seq,cb_flow,0)){ nerr++; return; } int n=0; for(int h=0;h<HB;h++) for(Flow*f=H[h],*nx;f;f=nx){ nx=f->next; if(f->miss>2){ drop(f); continue; } if(f->spk&&f->req&&f->npk>=NM&&f->tk[f->ntk-1].bu+f->tk[f->ntk-1].bd>15000&&(due(f,now)||(f->neval>=NAGE&&now-f->lastev>60))) todo[n++]=f; } sen=best; if(n){ nlg_begin(&rq,rq.family,FLOWML_CMD_GET_STATS,0); nlg_call(&rq,cb_stats,0); /* the accept threshold as it is now */ } for(int i=0;i<n;i++) decide(todo[i],now,1); if(rf&&cursq%5==0) for(int h=0;h<HB;h++) for(Flow*f=H[h];f;f=f->next) if(f->spk&&f->req&&(rall||(f->rp!=443&&f->rp!=80))&&f->tk[f->ntk-1].bu+f->tk[f->ntk-1].bd>15000) { int k=feats5(f,now); row(f,now-f->t0,k); } if(rf) fflush(rf); for(int i=0;i<nagain;i++){ nlg_begin(&rq,rq.family,FLOWML_CMD_RECLASSIFY,0); nlg_put_u32(&rq,FLOWML_A_FID,again[i]); nlg_call(&rq,0,0); } }
/* conntrack counters of one flow (19 us) */
static int put(uint8_t*p,int t,const void*d,int l){ struct nfa*a=(void*)p; a->len=l+4; a->type=t; memcpy(p+4,d,l); return (l+7)&~3; }
static int ct_get(int s,Flow*f,uint64_t*by){ uint8_t m[128]={0}; struct nlmsghdr*h=(void*)m; static uint32_t seq; h->nlmsg_type=1<<8|1; h->nlmsg_flags=NLM_F_REQUEST; h->nlmsg_seq=++seq; m[16]=2; uint8_t a[16]={0},b[24]={0},t[64]={0}; int la=put(a,1,&f->cip,4); la+=put(a+la,2,&f->rip,4); int lb=put(b,1,&f->proto,1); uint16_t p=htons(f->cp); lb+=put(b+lb,2,&p,2); p=htons(f->rp); lb+=put(b+lb,3,&p,2);
  int lt=put(t,1|0x8000,a,la); lt+=put(t+lt,2|0x8000,b,lb); h->nlmsg_len=20+put(m+20,1|0x8000,t,lt); if(send(s,m,h->nlmsg_len,0)<0) return -1; static uint8_t r[8192]; int n; do { n=recv(s,r,sizeof r,0); if(n<20) return -1; h=(void*)r; } while(h->nlmsg_seq!=seq); if(h->nlmsg_type==NLMSG_ERROR) return -1; uint64_t k; ctr(r+20,n-20,9,&k,by); ctr(r+20,n-20,10,&k,by+1); return 0; }
int main(int c,char**v){ if(c<2||model_load(v[1])){ fprintf(stderr,"flowml-off MODEL.fcm [-v] [-R ROWS.csv]\n"); return 1; } for(int i=2;i<c;i++){ if(!strcmp(v[i],"-v")) verb=1; else if((!strcmp(v[i],"-r")||!strcmp(v[i],"-R"))&&i+1<c){ rall=v[i][1]=='R'; rf=fopen(v[++i],"a"); } } if(nlg_open(&rq)||nlg_open(&ev)){ fprintf(stderr,"flowml netlink family not found: is flowml_core.ko loaded?\n"); return 1; } if(!ev.grp_fallback||nlg_join(&ev,ev.grp_fallback)){ fprintf(stderr,"cannot join the fallback group\n"); return 1; }
  int ns=nl_open(); if(ns<0) return 1; int n=remap(); fprintf(stderr,"flowml-off: %d trees, %d features, %d of %d classes known to the kernel\n",M->ntree,M->nfeat,n,NC); if(n!=NC) return 1; struct sigaction sa={.sa_handler=onsig}; sigaction(SIGINT,&sa,0); sigaction(SIGTERM,&sa,0); setvbuf(stdout,0,_IOLBF,0); double t00=now_s(),next=t00; lastsync=t00; uint64_t sb[2]={0},w[2]; Flow*ss=0;
  while(!stop){ double now=now_s(); if(now>=next){ next=now+POLL; int go=0; if(sen&&now<lastsync+EARLY) next=lastsync+EARLY; else if(sen){ if(ct_get(ns,sen,w)) sen=0; else if(ss!=sen){ ss=sen; memcpy(sb,w,16); } else if(memcmp(w,sb,16)&&now-lastsync>.5){ go=1; struct timespec z={0,60000000}; nanosleep(&z,0); now=now_s(); } }
      if(!sen) next=lastsync+SYNC; if(go||now-lastsync>(sen?1.25:SYNC-.005)){ sync_all(now); ss=0; if(sen&&!ct_get(ns,sen,sb)) ss=sen; next=lastsync+(sen?EARLY:SYNC); } }
    int ms=(next-now_s())*1000+.999; if(ms<0) ms=0; struct pollfd p={ev.fd,POLLIN,0}; if(poll(&p,1,ms)>0){ int r=nlg_recv(&ev,0,cb_req,0); if(r==-ENOBUFS) nerr++; else if(r<0&&r!=-EINTR) break; } }
  struct rusage u; getrusage(RUSAGE_SELF,&u); double cpu=u.ru_utime.tv_sec+u.ru_stime.tv_sec+(u.ru_utime.tv_usec+u.ru_stime.tv_usec)/1e6,wl=now_s()-t00; fprintf(stderr,"flowml-off: kernel-decided %ld requests %ld decisions %ld (mean %.0f us, max %.0f us) class changes %ld held %ld errors %ld syncs %ld | cpu %.2f s of %.0f s = %.2f%% of one core | rss %ld kB\n",nker,nreq,ndec,ndec?us/ndec:0,usmax,nrel,nheld,nerr,ndump,cpu,wl,100*cpu/wl,u.ru_maxrss); return 0; }
