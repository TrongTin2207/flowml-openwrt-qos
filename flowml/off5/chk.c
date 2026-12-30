#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <math.h>
#include "model5.h"
int main(int c,char**v){ if(model_load(v[1])) return 1; FILE*a=fopen(v[2],"rb"),*b=fopen(v[3],"rb"); float x[512],p[5],q[5],e=0; int n=0; while(fread(x,4,M->nfeat,a)==(size_t)M->nfeat&&fread(q,4,5,b)==5){ predict5(x,-1,p); for(int i=0;i<5;i++) if(fabsf(p[i]-q[i])>e) e=fabsf(p[i]-q[i]); n++; } printf("rows %d max diff %g\n",n,e); }
