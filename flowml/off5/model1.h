// model file: gradient-boosted trees (float compare, as XGBoost) + server-prefix history tables. Little endian.
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
typedef struct { int32_t feat; float v; int32_t l, r; } Nd;                  // feat<0: leaf, v = value; else go left if x<v
typedef struct { uint32_t pfx; float rate, logn; } Pf;                       // pfx in host order, masked
typedef struct { char magic[4]; int32_t nfeat, ntree, nnode, np[3]; float base, thr; } Hd;
static Hd*M; static int32_t*Mroot; static Nd*Mnd; static Pf*Mpf[3]; static const uint32_t PM[3]={0xffffffffu,0xffffff00u,0xffff0000u};
static int model_load(const char*fn){ int fd=open(fn,O_RDONLY); struct stat s; if(fd<0||fstat(fd,&s)) return -1; uint8_t*p=malloc(s.st_size); if(read(fd,p,s.st_size)!=s.st_size) return -1; close(fd); M=(Hd*)p; if(memcmp(M->magic,"FCM1",4)&&memcmp(M->magic,"FCM2",4)) return -1;
  Mroot=(int32_t*)(p+sizeof(Hd)); Mnd=(Nd*)(Mroot+M->ntree); Mpf[0]=(Pf*)(Mnd+M->nnode); Mpf[1]=Mpf[0]+M->np[0]; Mpf[2]=Mpf[1]+M->np[1]; return (uint8_t*)(Mpf[2]+M->np[2])-p==s.st_size?0:-1; }
static int ip_feats(uint32_t rip,float*o){ uint32_t a=ntohl(rip); for(int j=0;j<3;j++){ uint32_t k=a&PM[j]; int lo=0,hi=M->np[j]; while(lo<hi){ int m=(lo+hi)/2; if(Mpf[j][m].pfx<k) lo=m+1; else hi=m; } int ok=lo<M->np[j]&&Mpf[j][lo].pfx==k; o[2*j]=ok?Mpf[j][lo].rate:0.3f; o[2*j+1]=ok?Mpf[j][lo].logn:0; } return 6; }
static float predict(const float*x){ float s=M->base; for(int t=0;t<M->ntree;t++){ Nd*n=&Mnd[Mroot[t]]; while(n->feat>=0) n=&Mnd[x[n->feat]<n->v?n->l:n->r]; s+=n->v; } return M->magic[3]=='2'?s:1/(1+expf(-s)); }      // FCM2: averaged class probabilities (ExtraTrees)
