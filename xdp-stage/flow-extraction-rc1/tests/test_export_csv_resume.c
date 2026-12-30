/* Reuse exact exporter output initialization code under host unit test. */
#define main export_program_main_for_unit_test
#include "../userspace/export_windows.c"
#undef main
#include <assert.h>
int main(void) {
    char path[]="build/test_resume_XXXXXX";
    int fd=mkstemp(path);assert(fd>=0);close(fd);
    FILE *f=fopen(path,"a+");assert(f);
    assert(csv_repair_tail(f)==0);
    assert(csv_ensure_header(f,8,path)==0);
    assert(fwrite("incomplete,record",1,17,f)==17);
    assert(fflush(f)==0);assert(fclose(f)==0);
    f=fopen(path,"a+");assert(f);
    assert(csv_repair_tail(f)==0);
    assert(csv_ensure_header(f,8,path)==0);
    assert(csv_ensure_header(f,16,path)!=0);
    fclose(f);
    f=fopen(path,"rb");assert(f);
    assert(fseek(f,0,SEEK_END)==0);
    long n=ftell(f);assert(n>0);
    char *data=calloc((size_t)n+1,1);assert(data);
    assert(fseek(f,0,SEEK_SET)==0);
    assert(fread(data,1,(size_t)n,f)==(size_t)n);
    assert(data[n-1]=='\n');
    assert(!strstr(data,"incomplete,record"));
    free(data);fclose(f);
    assert(unlink(path)==0);
    puts("PASS exporter resume: append header, remove torn tail, reject conflicting N");
    return 0;
}
