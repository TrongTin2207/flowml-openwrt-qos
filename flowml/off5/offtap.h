// offload variant of flowtap.h: first NPK wire packets (bit 1 of up = first wire packet of an skb), fast counters. Flow table, packet tap (first packets) and conntrack counters. No DNS: port 53/853/5353 is dropped by the socket filter and in code.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <linux/netlink.h>
#ifndef NPK
#define NPK 256
#endif
#ifndef NTICK
#define NTICK 3000
#endif
#define NCH 600
#define HB 4096
#define MAXF 20000
typedef struct { uint32_t dt; uint16_t len; uint8_t up; } Pk;               // us since flow start, IP length, direction
typedef struct { float t; uint32_t pu, bu, pd, bd; int sq; } Tk;                     // cumulative counters at t seconds since flow start
typedef struct { uint32_t t, dur, dn; uint16_t req, ndn, ack; } Ch;            // one chunk: request at t ms (req = its IP length, 0 = continuation after a tick), then downlink bytes/packets
typedef struct Flow { uint8_t mid; /* first seen while already running: the first 32 packets are unknown */ Ch*ch; int nch, cch; uint8_t open; uint32_t spk; double lastreq; struct Flow *next; uint32_t cip, rip; uint16_t cp, rp; uint8_t proto, gone, lab; uint16_t npk; uint32_t nskb; double t0, seen; uint32_t ctid;
  uint32_t rawdt; double lastev; uint32_t fid, base[4]; uint16_t seq; uint8_t key[40], req, cls, miss, hasbase; Pk pk[NPK]; Tk *tk; int ntk, ctk; uint32_t lpu, lbu, lpd, lbd; float nexteval; float p; int neval; } Flow;
static Flow *H[HB]; static int nflows; static uint32_t lan_net, lan_mask, only_ip; static uint64_t n_pkts, n_ticks;
static double now_s(void){ struct timespec t; clock_gettime(CLOCK_REALTIME,&t); return t.tv_sec+t.tv_nsec*1e-9; }
static unsigned hsh(uint32_t a,uint32_t b,uint16_t c,uint16_t d,uint8_t p){ uint32_t h=a*2654435761u^b*2246822519u^((uint32_t)c<<16|d)*3266489917u^p; h^=h>>15; return (h*2654435761u)>>20; }
static int is_dns(uint16_t rp){ return rp==53||rp==853||rp==5353||rp==5355; }
static Flow *get(uint32_t cip,uint32_t rip,uint16_t cp,uint16_t rp,uint8_t pr,int mk,double now){
  unsigned h=hsh(cip,rip,cp,rp,pr)%HB; for(Flow*f=H[h];f;f=f->next) if(f->cip==cip&&f->rip==rip&&f->cp==cp&&f->rp==rp&&f->proto==pr&&!f->gone) return f;
  if(!mk||nflows>=MAXF) return 0; Flow*f=calloc(1,sizeof*f); if(!f) return 0; f->cip=cip;f->rip=rip;f->cp=cp;f->rp=rp;f->proto=pr;f->t0=f->seen=now;f->next=H[h];H[h]=f;nflows++; return f; }
static int is_lan(uint32_t ip){ return (ip&lan_mask)==lan_net && (!only_ip||ip==only_ip); }
static int wanted(uint32_t cip,uint32_t rip,uint16_t rp){ return is_lan(cip)&&(rip&lan_mask)!=lan_net&&(ntohl(rip)>>28)!=14&&rip!=0xffffffffu&&!is_dns(rp); }
static Ch*ch_new(Flow*f,double now,int req){ if(f->nch>=NCH) return 0; if(f->nch==f->cch){ f->cch=f->cch?f->cch*2:8; f->ch=realloc(f->ch,f->cch*sizeof(Ch)); } Ch*c=&f->ch[f->nch++]; *c=(Ch){(now-f->t0)*1e3,0,0,req,0,0}; f->open=1; return c; }
static void chunk(Flow*f,double now,int up,int len,int hd,int mss){ int seg=len>hd?(len-hd+mss-1)/mss:1; Ch*c=f->open?&f->ch[f->nch-1]:0;
  if(up&&len>120){ if(c&&c->ndn==0&&now-f->lastreq<.002){ f->lastreq=now; return; } f->lastreq=now; if(ch_new(f,now,len)) f->spk++; return; }
  if(!c&&!(c=ch_new(f,now,0))) return; f->spk+=seg; if(up) c->ack+=seg; else { c->dn+=len; c->ndn+=seg; c->dur=(now-f->t0)*1e3-c->t; } }
static void on_pkt(uint8_t*b,int n,double now){
  if(n<34||b[12]!=8||b[13]!=0) return; uint8_t*ip=b+14; int ihl=(ip[0]&15)*4; uint8_t pr=ip[9]; if((pr!=6&&pr!=17)||(ip[6]&0x1f)||ip[7]) return; if(n<14+ihl+8) return;
  uint32_t s,d; memcpy(&s,ip+12,4); memcpy(&d,ip+16,4); uint8_t*l4=ip+ihl; uint16_t sp=l4[0]<<8|l4[1], dp=l4[2]<<8|l4[3]; int len=ip[2]<<8|ip[3], up; Flow*f;
  if(wanted(s,d,dp)){ up=1; f=get(s,d,sp,dp,pr,1,now); } else if(wanted(d,s,sp)){ up=0; f=get(d,s,dp,sp,pr,0,now); } else return;
  if(!f) return; n_pkts++; f->seen=now; f->nskb++; int fs=2; int hd=ihl+(pr==6?(l4[12]>>4)*4:8), pay=len-hd, mss=1500-hd;       // undo GRO: one entry per wire packet
  chunk(f,now,up,len,hd,mss);
  do { int x=pay>mss?mss:pay; if(f->npk<NPK){ Pk*p=&f->pk[f->npk++]; double dt=(now-f->t0)*1e6; p->dt=dt<4e9?dt:4e9; p->len=x+hd; p->up=up|fs; fs=0; } pay-=mss; } while(pay>0); }
static int pkt_open(const char*ifn){ int s=socket(AF_PACKET,SOCK_RAW,0); if(s<0) return -1; struct sockaddr_ll a={.sll_family=AF_PACKET,.sll_protocol=htons(ETH_P_ALL),.sll_ifindex=if_nametoindex(ifn)};
  int r=4<<20; setsockopt(s,SOL_SOCKET,SO_RCVBUFFORCE,&r,sizeof r); if(!a.sll_ifindex||bind(s,(void*)&a,sizeof a)) return -1; return s; }
// --- conntrack dump
static void close_chunks(void){ for(int i=0;i<HB;i++) for(Flow*f=H[i];f;f=f->next) f->open=0; }        // at every tick, so a chunk never spans a decision
static int nl_open(void){ int s=socket(AF_NETLINK,SOCK_RAW,12); struct sockaddr_nl a={.nl_family=AF_NETLINK}; int r=4<<20; setsockopt(s,SOL_SOCKET,SO_RCVBUFFORCE,&r,sizeof r); if(s<0||bind(s,(void*)&a,sizeof a)) return -1; return s; }
struct nfa { uint16_t len,type; };
static uint8_t *att(uint8_t*p,int n,int type,int*l){ while(n>=4){ struct nfa*a=(void*)p; if(a->len<4||a->len>n) return 0; if((a->type&0x3fff)==type){ *l=a->len-4; return p+4; } int k=(a->len+3)&~3; p+=k; n-=k; } return 0; }
static uint64_t be64(uint8_t*p){ uint64_t v=0; for(int i=0;i<8;i++) v=v<<8|p[i]; return v; }
static void ctr(uint8_t*p,int n,int type,uint64_t*pk,uint64_t*by){ int l,m; uint8_t*a=att(p,n,type,&l),*x; *pk=*by=0; if(!a) return; if((x=att(a,l,1,&m))) *pk=be64(x); if((x=att(a,l,2,&m))) *by=be64(x); }
static void tick_flow(Flow*f,double now,uint64_t pu,uint64_t bu,uint64_t pd,uint64_t bd){
  if(pu==f->lpu&&bu==f->lbu&&pd==f->lpd&&bd==f->lbd) return; if(pu<f->lpu||pd<f->lpd) return; f->lpu=pu;f->lbu=bu;f->lpd=pd;f->lbd=bd; if(f->ntk>=NTICK) return;
  if(f->ntk==f->ctk){ f->ctk=f->ctk?f->ctk*2:8; f->tk=realloc(f->tk,f->ctk*sizeof(Tk)); } f->tk[f->ntk++]=(Tk){now-f->t0,pu,bu,pd,bd,0}; }
static int ct_dump(int s,double now){                                        // one full dump; returns entries of interest
  struct { struct nlmsghdr h; uint8_t fam,ver; uint16_t res; } q={{.nlmsg_len=20,.nlmsg_type=1<<8|1,.nlmsg_flags=NLM_F_REQUEST|NLM_F_DUMP},2,0,0}; static uint8_t buf[1<<17]; int cnt=0; n_ticks++;
  static uint32_t seq; q.h.nlmsg_seq=++seq; if(send(s,&q,sizeof q,0)<0) return -1;
  for(;;){ int n=recv(s,buf,sizeof buf,0); if(n<=0){ if(errno==EINTR) continue; return -1; }
    for(struct nlmsghdr*h=(void*)buf;NLMSG_OK(h,n);h=NLMSG_NEXT(h,n)){ if(h->nlmsg_seq!=seq) continue; if(h->nlmsg_type==NLMSG_DONE) return cnt; if(h->nlmsg_type==NLMSG_ERROR) return -1;
      uint8_t*p=(uint8_t*)h+20; int m=h->nlmsg_len-20,l,k; uint8_t*t=att(p,m,1,&l); if(!t) continue; uint8_t*ip=att(t,l,1,&k),*x; int kk,ll=l; if(!ip) continue; uint32_t a=0,b=0; if((x=att(ip,k,1,&kk))) memcpy(&a,x,4); if((x=att(ip,k,2,&kk))) memcpy(&b,x,4);
      uint8_t*po=att(t,ll,2,&k); if(!po) continue; uint8_t pr=0; uint16_t sp=0,dp=0; if((x=att(po,k,1,&kk))) pr=*x; if((x=att(po,k,2,&kk))) sp=x[0]<<8|x[1]; if((x=att(po,k,3,&kk))) dp=x[0]<<8|x[1];
      if((pr!=6&&pr!=17)||!wanted(a,b,dp)) continue; uint64_t pu,bu,pd,bd; ctr(p,m,9,&pu,&bu); ctr(p,m,10,&pd,&bd); uint32_t id=0; if((x=att(p,m,12,&kk))) memcpy(&id,x,4);
      Flow*f=get(a,b,sp,dp,pr,0,now); if(f&&f->ctid&&id!=f->ctid){ f->gone=1; f=0; }                    // same tuple, new connection
      if(!f){ f=get(a,b,sp,dp,pr,1,now); if(!f) continue; if(n_ticks<=1) f->lab=255; }                      // flows older than the daemon: flagged, not reported
      f->ctid=id; f->seen=now; cnt++; tick_flow(f,now,pu,bu,pd,bd); } } }
