// 5-class gradient-boosted trees: tree i belongs to class i % 5; bias[0] for age < 1.5 s, bias[1] later
#include <fcntl.h>
#include <sys/stat.h>
#define NC 5
typedef struct { int32_t feat; float v; int32_t l, r; } Nd;
typedef struct { char magic[4]; int32_t nfeat, ntree, nnode; float bias[2][NC]; } Hd;
static Hd*M; static int32_t*Mroot; static Nd*Mnd;
static int model_load(const char*fn){ int fd=open(fn,O_RDONLY); struct stat s; if(fd<0||fstat(fd,&s)||s.st_size<(long)sizeof(Hd)) return -1; uint8_t*p=malloc(s.st_size); if(read(fd,p,s.st_size)!=s.st_size) return -1; close(fd); M=(Hd*)p; if(memcmp(M->magic,"FCM5",4)) return -1; Mroot=(int32_t*)(p+sizeof(Hd)); Mnd=(Nd*)(Mroot+M->ntree); return (uint8_t*)(Mnd+M->nnode)-p==s.st_size?0:-1; }
static int predict5(const float*x,int late,float*p){ float s[NC]={0},mx=-1e9,z=0; int b=0; for(int t=0;t<M->ntree;t++){ Nd*n=&Mnd[Mroot[t]]; while(n->feat>=0) n=&Mnd[x[n->feat]<n->v?n->l:n->r]; s[t%NC]+=n->v; } if(late>=0) for(int c=0;c<NC;c++) s[c]+=M->bias[late][c]; for(int c=0;c<NC;c++) if(s[c]>mx){ mx=s[c]; b=c; } for(int c=0;c<NC;c++) z+=p[c]=expf(s[c]-mx); for(int c=0;c<NC;c++) p[c]/=z; return b; }
