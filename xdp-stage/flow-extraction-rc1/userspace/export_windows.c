// SPDX-License-Identifier: GPL-2.0
/*
 * Safe-at-least-once window exporter.
 * The pending BPF HASH is a bounded, immutable once-published queue.
 * Windows are not removed until CSV append + fflush + fsync have succeeded.
 * A crash between sync and map delete may replay a row. Consumers must
 * deduplicate by (file,flow_id,subflow_idx); global live ordering not guaranteed.
 */
#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <linux/bpf.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "window_csv.h"
#include "window_order.h"
#include "delivery_commit.h"

#define WINDOW_BATCH_SIZE 64U
static volatile sig_atomic_t stopping=0;
static void on_signal(int sig) {(void)sig;stopping=1;}
static int bpf_sys(enum bpf_cmd cmd, union bpf_attr *a) {
    return (int)syscall(__NR_bpf,cmd,a,sizeof(*a));
}
static int open_pinned(const char *path) {
    union bpf_attr a={0};a.pathname=(uint64_t)(uintptr_t)path;
    return bpf_sys(BPF_OBJ_GET,&a);
}
static int map_next(int fd,const struct flow_window_key *key,struct flow_window_key *next) {
    union bpf_attr a={0};a.map_fd=(uint32_t)fd;
    a.key=(uint64_t)(uintptr_t)key;
    a.next_key=(uint64_t)(uintptr_t)next;
    return bpf_sys(BPF_MAP_GET_NEXT_KEY,&a);
}
static int map_get(int fd,const struct flow_window_key *key,struct flow_window_record *v) {
    union bpf_attr a={0};a.map_fd=(uint32_t)fd;
    a.key=(uint64_t)(uintptr_t)key;
    a.value=(uint64_t)(uintptr_t)v;
    return bpf_sys(BPF_MAP_LOOKUP_ELEM,&a);
}
static int map_delete(int fd,const struct flow_window_key *key) {
    union bpf_attr a={0};a.map_fd=(uint32_t)fd;
    a.key=(uint64_t)(uintptr_t)key;
    return bpf_sys(BPF_MAP_DELETE_ELEM,&a);
}
static int map_info(int fd,struct bpf_map_info *i) {
    union bpf_attr a={0};memset(i,0,sizeof(*i));
    a.info.bpf_fd=(uint32_t)fd;a.info.info_len=sizeof(*i);
    a.info.info=(uint64_t)(uintptr_t)i;
    return bpf_sys(BPF_OBJ_GET_INFO_BY_FD,&a);
}
static int valid_run_id(const char *s) {
    if(!s||!*s||strlen(s)>64) return 0;
    for(;*s;s++)if(!( (*s>='a'&&*s<='z') || (*s>='A'&&*s<='Z') ||
                       (*s>='0'&&*s<='9') || *s=='-'||*s=='_'||*s=='.'))return 0;
    return 1;
}
static void usage(const char *argv0) {
    fprintf(stderr,"Usage: %s --map PATH --out FILE.csv --n {8,16,32,64,128} "
       "--run-id UNIQUE_ID [--interval-ms 200] [--once]\n"
       "CSV is APPENDED; a crash after fsync and before map deletion may replay "
       "a window; deduplicate (file,flow_id,subflow_idx).\n",argv0);
}
static int parse_uint(const char *s,unsigned *out) {
    char *end=NULL;errno=0;
    unsigned long v=strtoul(s,&end,10);
    if(errno||end==s||*end||v>UINT32_MAX) return -1;
    *out=(unsigned)v;return 0;
}
/* Repair incomplete trailing CSV line before an append. This does not remove
 * complete replay duplicates: at-least-once is the explicit delivery policy.
 */
static int csv_repair_tail(FILE *f) {
    int fd=fileno(f);struct stat st;
    if(fstat(fd,&st)!=0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr,"Output must be a regular, seekable CSV file\n");return -1;
    }
    off_t size=st.st_size;
    if(!size) return 0;
    char last;
    if(pread(fd,&last,1,size-1)!=1) return -1;
    if(last=='\n')return 0;
    char buf[4096];off_t pos=size;
    while(pos>0) {
        size_t n=pos >= (off_t)sizeof(buf) ? sizeof(buf) : (size_t)pos;
        if(pread(fd,buf,n,pos-(off_t)n)!=(ssize_t)n)return -1;
        for(size_t i=n;i>0;i--)if(buf[i-1]=='\n') {
            off_t end=pos-(off_t)n+(off_t)i;
            fprintf(stderr,"Warning: repairing incomplete CSV tail (%lld bytes)\n",
                (long long)(size-end));
            if(ftruncate(fd,end)!=0)return -1;
            return fsync(fd);
        }
        pos-=(off_t)n;
    }
    fprintf(stderr,"Warning: repairing CSV file without newline\n");
    if(ftruncate(fd,0)!=0)return -1;
    return fsync(fd);
}
/* fsync the directory entry when the output CSV is newly created. */
static int sync_parent_directory(const char *path) {
    const char *last=strrchr(path,'/');
    char *dir=NULL;
    if(!last)dir=strdup(".");
    else if(last==path)dir=strdup("/");
    else dir=strndup(path,(size_t)(last-path));
    if(!dir)return -1;
    int dirfd=open(dir,O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    free(dir);
    if(dirfd<0)return -1;
    int rc=fsync(dirfd);
    int saved=errno;
    close(dirfd);
    errno=saved;
    return rc;
}
static int csv_ensure_header(FILE *f,unsigned n,const char *out_path) {
    char *head=NULL;size_t head_len=0;
    FILE *mem=open_memstream(&head,&head_len);
    if(!mem)return -1;
    int result=csv_header(mem,n);
    if(fclose(mem)!=0)result=-1;
    if(result || !head){free(head);return -1;}
    struct stat st;
    if(fstat(fileno(f),&st)!=0){free(head);return -1;}
    if(st.st_size==0) {
        if(fwrite(head,1,head_len,f)!=head_len || fflush(f)!=0 ||
           fsync(fileno(f))!=0 || sync_parent_directory(out_path)!=0){free(head);return -1;}
    } else {
        char *check=malloc(head_len);
        if(!check){free(head);return -1;}
        ssize_t got=pread(fileno(f),check,head_len,0);
        if(got!=(ssize_t)head_len || memcmp(check,head,head_len)) {
            fprintf(stderr,"Existing CSV header differs from requested N; use another --out path\n");
            result=-1;
        }
        free(check);
    }
    free(head);
    return result;
}
struct exporter_ctx { int map_fd;FILE *output;unsigned n;const char *run_id; };
static int deliver_write(void *opaque,const struct queued_window *w) {
    struct exporter_ctx *c=opaque;
    if(w->value.version!=FLOW_ABI_VERSION || w->value.n!=c->n) {
        fprintf(stderr,"Window ABI/N mismatch: left in map\n");return -1;
    }
    return csv_record(c->output,c->run_id,&w->key,&w->value,c->n);
}
static int deliver_sync(void *opaque) {
    struct exporter_ctx *c=opaque;
    if(fflush(c->output)!=0){perror("fflush");return -1;}
    if(fsync(fileno(c->output))!=0){perror("fsync CSV");return -1;}
    return 0;
}
static int deliver_remove(void *opaque,const struct flow_window_key *k) {
    struct exporter_ctx *c=opaque;
    if(map_delete(c->map_fd,k)!=0){perror("BPF_MAP_DELETE_ELEM after fsync");return -1;}
    return 0;
}
static unsigned collect_batch(int fd,struct queued_window *batch,int *failure) {
    struct flow_window_key previous={}, next={};
    const struct flow_window_key *p=NULL;
    unsigned count=0;
    while(count<WINDOW_BATCH_SIZE) {
        if(map_next(fd,p,&next)!=0) {
            if(errno!=ENOENT){perror("map enumerate");*failure=1;}
            break;
        }
        if(map_get(fd,&next,&batch[count].value)==0) {
            batch[count].key=next;
            ++count;
        } else if(errno!=ENOENT) {
            perror("map peek");*failure=1;break;
        }
        previous=next;
        p=&previous;
    }
    return count;
}
int main(int argc,char **argv) {
    /* RC policy: explicit run identifier is mandatory to prevent accidental
     * merging of captures after a reboot or creation of fresh pinned maps. */
    const char *map_path=NULL,*out_path=NULL,*run_id=NULL;
    unsigned n=0,interval_ms=200;
    int once=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--map") && i+1<argc)map_path=argv[++i];
        else if(!strcmp(argv[i],"--out") && i+1<argc)out_path=argv[++i];
        else if(!strcmp(argv[i],"--n") && i+1<argc) {
            if(parse_uint(argv[++i],&n)!=0){usage(argv[0]);return 2;}
        } else if(!strcmp(argv[i],"--run-id") && i+1<argc)run_id=argv[++i];
        else if(!strcmp(argv[i],"--interval-ms") && i+1<argc){
            if(parse_uint(argv[++i],&interval_ms)!=0){usage(argv[0]);return 2;}
        } else if(!strcmp(argv[i],"--once"))once=1;
        else {usage(argv[0]);return 2;}
    }
    if(!map_path||!out_path||!csv_valid_n(n)||!valid_run_id(run_id)||interval_ms>60000) {
        usage(argv[0]);return 2;
    }
    int fd=open_pinned(map_path);
    if(fd<0){perror("BPF_OBJ_GET");return 1;}
    struct bpf_map_info info;
    if(map_info(fd,&info)!=0 || info.type!=BPF_MAP_TYPE_HASH ||
       info.key_size!=sizeof(struct flow_window_key) ||
       info.value_size!=sizeof(struct flow_window_record)){
        fprintf(stderr,"Map ABI mismatch\n");close(fd);return 1;
    }
    /* Single consumer per map, even when using different CSV paths. */
    char lock_path[128];
    snprintf(lock_path,sizeof(lock_path),"/tmp/flowwin_map_%u.lock",info.id);
    int lock_fd=open(lock_path,O_CLOEXEC|O_CREAT|O_RDWR|O_NOFOLLOW,0600);
    if(lock_fd<0 || flock(lock_fd,LOCK_EX|LOCK_NB)!=0) {
        perror("Exporter per-map lock");if(lock_fd>=0)close(lock_fd);close(fd);return 1;
    }
    FILE *f=fopen(out_path,"a+");
    if(!f){perror("CSV open");close(lock_fd);close(fd);return 1;}
    if(flock(fileno(f),LOCK_EX|LOCK_NB)!=0 || csv_repair_tail(f)!=0 ||
       csv_ensure_header(f,n,out_path)!=0) {
        fprintf(stderr,"Cannot safely open output CSV\n");fclose(f);close(lock_fd);close(fd);return 1;
    }
    struct queued_window *batch=calloc(WINDOW_BATCH_SIZE,sizeof(*batch));
    if(!batch){perror("calloc batch");fclose(f);close(lock_fd);close(fd);return 1;}
    struct exporter_ctx ctx={.map_fd=fd,.output=f,.n=n,.run_id=run_id};
    const struct delivery_ops ops={.ctx=&ctx,.emit=deliver_write,
                                    .sync=deliver_sync,.remove=deliver_remove};
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);
    uint64_t exported=0;
    int failure=0;
    do {
        unsigned count=collect_batch(fd,batch,&failure);
        if(failure)break;
        if(count) {
            qsort(batch,count,sizeof(*batch),compare_windows);
            int result=delivery_commit_batch(batch,count,&ops,&exported);
            if(result!=0){
                fprintf(stderr,"Delivery failed at phase %d; pending keys not yet deleted remain for retry\n",result);
                failure=1;break;
            }
        }
        if(stopping)break;
        if(count==WINDOW_BATCH_SIZE)continue;
        if(once)break;
        struct timespec pause={.tv_sec=(time_t)(interval_ms/1000),
                               .tv_nsec=(long)((interval_ms%1000)*1000000)};
        nanosleep(&pause,NULL);
    }while(!stopping);
    fprintf(stderr,"exported=%" PRIu64 " invalid=%u (run_id=%s, N=%u; at-least-once)\n",
            exported,0U,run_id,n);
    free(batch);
    if(fclose(f)!=0){perror("CSV close");failure=1;}
    close(lock_fd);close(fd);
    return failure?1:0;
}
