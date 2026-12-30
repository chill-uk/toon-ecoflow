#define main daemon_main
#include "../toon-ecoflow.c"
#undef main
#include <assert.h>
int main(void){
    struct counter c={0};
    struct sample s={.group=123,.devices=5,.online=4,.raw=3781,.power=0};
    assert(!strcmp(advance(&c,&s,100),"incomplete")&&!c.group);
    s.online=5;assert(!strcmp(advance(&c,&s,101),"baseline")&&c.total==0);
    s.raw=3807;assert(!strcmp(advance(&c,&s,131),"advanced")&&c.total==26);
    s.raw=0;assert(!strcmp(advance(&c,&s,161),"reset-pending"));
    s.raw=3807;assert(!strcmp(advance(&c,&s,191),"unchanged")&&c.total==26);
    s.raw=0;assert(!strcmp(advance(&c,&s,221),"reset-pending"));
    s.raw=5;assert(!strcmp(advance(&c,&s,251),"reset-pending"));
    s.raw=20;assert(!strcmp(advance(&c,&s,281),"reset-confirmed")&&c.total==46&&c.resets==1);
    s.raw=21;s.online=4;assert(!strcmp(advance(&c,&s,311),"incomplete")&&c.total==46);
    s.online=5;s.group=124;assert(!strcmp(advance(&c,&s,341),"topology-changed")&&c.total==46);
    s.group=123;s.raw=1000000;assert(!strcmp(advance(&c,&s,371),"implausible-increase"));
    uint16_t w[]={0x4071,0xfbe7};assert(fabs(float32(w)-3.781)<0.0001);
    w[0]=0x7f80;w[1]=0;assert(isnan(float32(w)));
    char path[]="/tmp/toon-ecoflow-counter.XXXXXX";int fd=mkstemp(path);assert(fd>=0);close(fd);
    assert(save(path,&c)==0);struct counter restored={0};assert(load(path,&restored)==0);
    assert(restored.raw==20&&restored.total==46&&restored.resets==1);unlink(path);
    puts("counter tests passed");return 0;
}
