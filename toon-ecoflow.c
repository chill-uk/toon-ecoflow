/* SPDX-License-Identifier: MIT
 * Native read-only STREAM system monitor. Experimental BoxTalk target only.
 * Protocol references: chill-uk/solarpanel-plugins ECOFLOW 0.3.1;
 * Ierlandfan/freetoon-lvgl p1bridge (MIT), and on-device BoxTalk tests.
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define ROOT "a671f811-92cf-4e31-bd05-80c3782a2eb1"
#define DEV "a671f811-92cf-4e31-bd05-80c3782a2eb2"
#define MAX_WH INT64_C(2147483647) /* conservative Toon integer logger limit */
#define TIMEOUT 2500
static volatile sig_atomic_t stop;
static uint16_t tx;
static void handle_signal(int s) { (void)s; stop=1; }
static int64_t mono(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return -1;
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int ready(int fd, short events, int64_t end) {
    struct pollfd p={fd,events,0};
    for (;;) {
        int64_t left=end-mono();
        if (stop || left<=0) return -1;
        int n=poll(&p,1,(int)left);
        if(n>0) return (p.revents & events)?0:-1;
        if(n==0 || errno!=EINTR) return -1;
    }
}
static int connect4(const char *ip, unsigned port) {
    struct sockaddr_in a;
    memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons((uint16_t)port);
    if(inet_pton(AF_INET,ip,&a.sin_addr)!=1) return -1;
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0) return -1;
    if(fcntl(fd,F_SETFL,O_NONBLOCK)<0) goto fail;
    if(connect(fd,(struct sockaddr*)&a,sizeof a)<0) {
        if(errno!=EINPROGRESS || ready(fd,POLLOUT,mono()+TIMEOUT)) goto fail;
        int err=0; socklen_t len=sizeof err;
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len)<0 || err) goto fail;
    }
    return fd;
fail: close(fd); return -1;
}
static int transfer(int fd, void *buf, size_t n, int out, int64_t end) {
    unsigned char *p=buf;
    while(n) {
        if(ready(fd,out?POLLOUT:POLLIN,end)) return -1;
        ssize_t k=out?send(fd,p,n,MSG_NOSIGNAL):recv(fd,p,n,0);
        if(k<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK)) continue;
        if(k<=0) return -1;
        p+=k; n-=(size_t)k;
    }
    return 0;
}
static uint16_t be16(const unsigned char *p){return (uint16_t)((p[0]<<8)|p[1]);}
static void put16(unsigned char *p,uint16_t v){p[0]=(unsigned char)(v>>8);p[1]=(unsigned char)v;}
static int read_regs(const char *ip,unsigned port,unsigned unit,uint16_t addr,unsigned count,uint16_t *words) {
    if(count<1 || count>3) return -1;
    for(int attempt=0;attempt<2 && !stop;attempt++) {
        unsigned char req[12]={0,0,0,0,0,6,0,3,0,0,0,0}, head[7],body[8];
        uint16_t id=++tx; put16(req,id);req[6]=(unsigned char)unit;
        put16(req+8,addr);put16(req+10,(uint16_t)count);
        int fd=connect4(ip,port);
        if(fd<0) continue;
        int64_t end=mono()+TIMEOUT;
        int ok=!transfer(fd,req,sizeof req,1,end) && !transfer(fd,head,sizeof head,0,end);
        if(ok) {
            unsigned len=be16(head+4);
            ok=be16(head)==id && be16(head+2)==0 && head[6]==unit &&
                len==3+count*2 && !transfer(fd,body,len-1,0,end) &&
                body[0]==3 && body[1]==count*2;
        }
        close(fd);
        if(ok) { for(unsigned i=0;i<count;i++) words[i]=be16(body+2+i*2);return 0; }
    }
    fprintf(stderr,"FC03 read failed: 0x%04x\n",addr);return -1;
}
static double float32(const uint16_t *w) {
    uint32_t bits=((uint32_t)w[0]<<16)|w[1];
    unsigned exp=(bits>>23)&255u;
    if(exp==255) return NAN;
    double v=ldexp((double)((bits&0x7fffffu)+(exp?0x800000u:0)),exp?(int)exp-150:-149);
    return bits>>31?-v:v;
}
struct sample {uint32_t group; unsigned devices,online; int64_t raw; double power;};
static int sample_read(const char *ip,unsigned port,unsigned unit,struct sample *s) {
    uint16_t t[3],g[2],p[2],e[2],t2[3],g2[2];
    if(read_regs(ip,port,unit,0xAC41,3,t)||t[1]!=1||!t[0]||t[2]>t[0]||
       read_regs(ip,port,unit,0xAC45,2,g)||
       read_regs(ip,port,unit,0x9E4B,2,p)||read_regs(ip,port,unit,0xA511,2,e)||
       read_regs(ip,port,unit,0xAC41,3,t2)||read_regs(ip,port,unit,0xAC45,2,g2)) return -1;
    if(memcmp(t,t2,sizeof t)||memcmp(g,g2,sizeof g)) return -1;
    double kwh=float32(e);s->power=float32(p);
    s->group=((uint32_t)g[0]<<16)|g[1];s->devices=t[0];s->online=t[2];
    if(!s->group||!isfinite(kwh)||kwh<0||kwh*1000>MAX_WH||
       !isfinite(s->power)||s->power<0||s->power>100000) return -1;
    s->raw=(int64_t)(kwh*1000+0.5);return 0;
}
struct counter {uint32_t group;unsigned devices;int64_t raw,total,updated;unsigned resets;
    int64_t first,last,pending_at;unsigned pending;};
static int accepted(const char *s) {
    return !strcmp(s,"baseline")||!strcmp(s,"advanced")||!strcmp(s,"unchanged")||!strcmp(s,"reset-confirmed");
}
static const char *advance(struct counter *c,const struct sample *s,int64_t now) {
    if(c->group && (c->group!=s->group||c->devices!=s->devices)) {c->pending=0;return "topology-changed";}
    if(s->online!=s->devices){c->pending=0;return "incomplete";}
    if(!c->group){c->group=s->group;c->devices=s->devices;c->raw=s->raw;c->updated=now;return "baseline";}
    if(now<c->updated){c->pending=0;return "clock-regressed";}
    if(s->raw>=c->raw){
        int64_t d=s->raw-c->raw;
        if(d>100000.0*(now-c->updated)/3600+100 || d>MAX_WH-c->total) return "implausible-increase";
        c->pending=0;c->raw=s->raw;c->total+=d;c->updated=now;
        return d?"advanced":"unchanged";
    }
    if(!c->pending||s->raw<c->last||now-c->pending_at>900){
        c->pending=0;
        if(s->raw>10||c->raw<100)return "decrease-needs-review";
        c->first=c->last=s->raw;c->pending_at=now;c->pending=1;return "reset-pending";
    }
    if(now<=c->pending_at)return "reset-pending";
    if(s->raw-c->last>100000.0*(now-c->pending_at)/3600+100){c->pending=0;return "implausible-reset";}
    c->last=s->raw;c->pending_at=now;if(c->pending<3)c->pending++;
    if(c->pending>=3&&s->raw>c->first){
        int64_t d=s->raw-c->first;
        if(d>MAX_WH-c->total||c->resets==UINT32_MAX)return "counter-limit";
        c->total+=d;c->raw=s->raw;c->updated=now;c->resets++;c->pending=0;return "reset-confirmed";
    }
    return "reset-pending";
}
/* Small, atomic checkpoint. Pending resets intentionally not persisted:
 * after a crash they must be confirmed again; never silently accept a drop. */
static int load(const char *path,struct counter *c) {
    FILE *f=fopen(path,"r");if(!f)return errno==ENOENT?1:-1;
    char extra;int n=fscanf(f,"STREAM1 %"SCNu32" %u %"SCNd64" %"SCNd64" %"SCNd64" %u %c",
        &c->group,&c->devices,&c->raw,&c->total,&c->updated,&c->resets,&extra);
    int err=ferror(f);fclose(f);
    return n==6&&!err&&c->group&&c->devices&&c->devices<=65535&&c->raw>=0&&c->raw<=MAX_WH&&
        c->total>=0&&c->total<=MAX_WH&&c->updated>0?0:-1;
}
static int save(const char *path,const struct counter *c) {
    char tmp[1024],dir[1024];if(strlen(path)>900)return -1;
    snprintf(tmp,sizeof tmp,"%s.tmp.XXXXXX",path);
    int fd=mkstemp(tmp);if(fd<0)return -1;
    FILE *f=fdopen(fd,"w");if(!f){close(fd);unlink(tmp);return -1;}
    int ok=fprintf(f,"STREAM1 %"PRIu32" %u %"PRId64" %"PRId64" %"PRId64" %u\n",
        c->group,c->devices,c->raw,c->total,c->updated,c->resets)>0;
    if(fflush(f)||fsync(fd))ok=0;
    if(fclose(f))ok=0;
    if(!ok||rename(tmp,path)){unlink(tmp);return -1;}
    strcpy(dir,path);char *slash=strrchr(dir,'/');
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    fd=open(dir,O_RDONLY);if(fd<0)return -1;
    int result=fsync(fd);close(fd);return result;
}
static int frame(int fd,const char *xml){return transfer(fd,(void*)xml,strlen(xml)+1,1,mono()+TIMEOUT);}
static int bxt_publish(int *fd,int64_t total) {
    char msg[1024];
    if(*fd>=0){
        char sink[1024];ssize_t n;
        do{n=recv(*fd,sink,sizeof sink,0);}while(n>0);
        if(n==0||(n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)){close(*fd);*fd=-1;}
    }
    if(*fd<0){
        *fd=connect4("127.0.0.1",1337);if(*fd<0)return -1;
        snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:connect\" uuid=\""ROOT"\" type=\"urn:schemas-hcb-hae-com:device:hcb-ecoflow-test:1\" version=\"v\" eofMarker=\"NULL\" sessionKey=\"%ld-%ld\"></discovery>",(long)getpid(),(long)time(NULL));
        if(frame(*fd,msg))goto fail;
    }
    /* Reannounce before every test notification so restarted subscribers see it. */
    if(frame(*fd,"<discovery nts=\"ssdp:alive\" uuid=\""ROOT"\" type=\"urn:schemas-hcb-hae-com:device:hcb-ecoflow-test:1\" version=\"v\"><device uuid=\""DEV"\" type=\"urn:schemas-hcb-hae-com:device:outputDevice\" intAddr=\"ecoflow_test\" version=\"1\"><service type=\"ElectricityQuantityMeter\" version=\"(null)\"/></device></discovery>"))goto fail;
    snprintf(msg,sizeof msg,"<notify uuid=\""DEV"\" serviceid=\"urn:hcb-hae-com:serviceId:ElectricityQuantityMeter\"><CurrentElectricityQuantity>%"PRId64"</CurrentElectricityQuantity></notify>",total);
    if(frame(*fd,msg))goto fail;
    return 0;
fail:close(*fd);*fd=-1;return -1;
}
static int number(const char *s,unsigned lo,unsigned hi,unsigned *out){
    char *end;errno=0;unsigned long n=strtoul(s,&end,10);
    if(errno||!*s||*end||n<lo||n>hi)return -1;
    *out=(unsigned)n;return 0;
}
static void usage(void){fprintf(stderr,"Usage: toon-ecoflow --host IPv4 [--port 502] [--unit 1] [--interval 30] [--once] [--state PATH [--init]] [--publish-test]\n");}
int main(int argc,char **argv){
    const char *ip=NULL,*path=NULL;unsigned port=502,unit=1,interval=30;int once=0,init=0,pub=0,lock=-1,fd=-1,rc=0;
    for(int i=1;i<argc;i++){
        const char *a=argv[i];
        if(!strcmp(a,"--once"))once=1;
        else if(!strcmp(a,"--init"))init=1;
        else if(!strcmp(a,"--publish-test"))pub=1;
        else if(i+1<argc&&!strcmp(a,"--host"))ip=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--state"))path=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--port")){if(number(argv[++i],1,65535,&port))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--unit")){if(number(argv[++i],1,247,&unit))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--interval")){if(number(argv[++i],5,3600,&interval))goto bad;}
        else goto bad;
    }
    struct in_addr addr;
    if(!ip||inet_pton(AF_INET,ip,&addr)!=1||((init||pub)&&!path))goto bad;
    struct counter c={0},durable={0};int64_t checkpoint=0;
    if(path){
        char l[1024];if(strlen(path)>900)goto bad;
        snprintf(l,sizeof l,"%s.lock",path);lock=open(l,O_CREAT|O_RDWR,0600);
        if(lock<0||flock(lock,LOCK_EX|LOCK_NB)){fprintf(stderr,"state lock failed\n");return 2;}
        int result=load(path,&c);
        if((result==1&&!init)||result<0||(result==0&&init)){fprintf(stderr,"state missing/corrupt or already initialized; refusing\n");return 2;}
        durable=c;checkpoint=mono();
    }
    signal(SIGINT,handle_signal);signal(SIGTERM,handle_signal);signal(SIGPIPE,SIG_IGN);
    do{
        struct sample s={0};int64_t now=(int64_t)time(NULL);
        if(sample_read(ip,port,unit,&s)||now<=0){
            c.pending=0;puts("{\"result\":\"error\",\"status\":\"read-failed\"}");rc=1;
        }else{
            const char *status=advance(&c,&s,now);
            int ok=accepted(status);int persisted=1;
            if(path&&ok&&(!durable.group||c.resets!=durable.resets||
                 (c.total!=durable.total&&mono()-checkpoint>=300000))){
                if(save(path,&c)){persisted=0;fprintf(stderr,"checkpoint failed; publication held\n");}
                else{durable=c;checkpoint=mono();}
            }
            int published=pub&&ok&&persisted&&durable.group&& !bxt_publish(&fd,durable.total);
            printf("{\"result\":\"ok\",\"groupId\":%"PRIu32",\"deviceCount\":%u,\"onlineCount\":%u,\"pvPowerW\":%.3f,\"rawSolarWh\":%"PRId64",\"adjustedSolarWh\":%"PRId64",\"status\":\"%s\",\"resetCount\":%u,\"publishedTest\":%s}\n",
                s.group,s.devices,s.online,s.power,s.raw,c.total,status,c.resets,published?"true":"false");
            rc=ok&&persisted&&(!pub||published)?0:1;
        }
        fflush(stdout);
        if(once||stop)break;
        for(unsigned t=0;t<interval&&!stop;t++)sleep(1);
    }while(!stop);
    if(fd>=0){frame(fd,"<discovery nts=\"ssdp:byebye\" uuid=\""ROOT"\"></discovery>");close(fd);}
    if(lock>=0)close(lock);
    return rc;
bad:usage();return 2;
}
