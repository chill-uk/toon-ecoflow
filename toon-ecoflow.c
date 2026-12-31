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
#define POWER_DEV "a671f811-92cf-4e31-bd05-80c3782a2eb4"
/* Different identities from both the test loggers and native P1 devices. */
#define NATIVE_ROOT "a671f811-92cf-4e31-bd05-80c3782a2eb9"
#define NATIVE_QUANTITY "a671f811-92cf-4e31-bd05-80c3782a2eba"
#define NATIVE_POWER "a671f811-92cf-4e31-bd05-80c3782a2ebb"
#define MAX_WH INT64_C(2147483647) /* conservative Toon integer logger limit */
#define TIMEOUT 2500
#define MODBUS_TIMEOUT 5000
static unsigned request_gap_ms=2000;
static int verbose;
static int64_t last_request_end=-1;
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
        if (stop || left<=0) {errno=stop?EINTR:ETIMEDOUT;return -1;}
        int n=poll(&p,1,(int)left);
        if(n>0) {if(p.revents & events)return 0;errno=ECONNRESET;return -1;}
        if(n==0){errno=ETIMEDOUT;return -1;}
        if(errno!=EINTR)return -1;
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
        if(getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len)<0) goto fail;
        if(err){errno=err;goto fail;}
    }
    return fd;
fail: {int saved=errno;close(fd);errno=saved;return -1;}
}
static int transfer(int fd, void *buf, size_t n, int out, int64_t end) {
    unsigned char *p=buf;
    while(n) {
        if(ready(fd,out?POLLOUT:POLLIN,end)) return -1;
        ssize_t k=out?send(fd,p,n,MSG_NOSIGNAL):recv(fd,p,n,0);
        if(k<0 && (errno==EINTR || errno==EAGAIN || errno==EWOULDBLOCK)) continue;
        if(k<=0) {if(k==0)errno=ECONNRESET;return -1;}
        p+=k; n-=(size_t)k;
    }
    return 0;
}
static uint16_t be16(const unsigned char *p){return (uint16_t)((p[0]<<8)|p[1]);}
static void put16(unsigned char *p,uint16_t v){p[0]=(unsigned char)(v>>8);p[1]=(unsigned char)v;}
/* Keep separate TCP connections, as in the working Solar Panel transport.
 * Pace all requests (including retries); never overlap them. */
static int wait_request_gap(void) {
    if(last_request_end<0)return stop?-1:0;
    for(;;){
        int64_t now=mono(),left=last_request_end+request_gap_ms-now;
        if(stop||now<0)return -1;
        if(left<=0)return 0;
        struct timespec pause={(time_t)(left/1000),(long)(left%1000)*1000000L};
        if(nanosleep(&pause,NULL)&&errno!=EINTR)return -1;
    }
}
static int read_regs(const char *ip,unsigned port,unsigned unit,uint16_t addr,unsigned count,uint16_t *words) {
    if(count<1 || count>3) return -1;
    for(int attempt=1;attempt<=3 && !stop;attempt++) {
        unsigned char req[12]={0,0,0,0,0,6,0,3,0,0,0,0},head[7],body[8];
        uint16_t id=++tx;put16(req,id);req[6]=(unsigned char)unit;
        put16(req+8,addr);put16(req+10,(uint16_t)count);
        if(wait_request_gap())return -1;
        if(verbose)fprintf(stderr,"FC03 0x%04x count=%u tx=%u attempt=%d/3\n",addr,count,id,attempt);
        const char *stage="connect";
        int fd=connect4(ip,port),ok=0,permanent=0;
        char detail[160]="";
        if(fd<0)goto io_error;
        int64_t end=mono()+MODBUS_TIMEOUT;
        stage="send";
        if(transfer(fd,req,sizeof req,1,end))goto io_error;
        stage="response header";
        if(transfer(fd,head,sizeof head,0,end))goto io_error;
        unsigned len=be16(head+4);
        if(be16(head)!=id||be16(head+2)!=0||head[6]!=unit||
           len<3||len>sizeof body+1){
            snprintf(detail,sizeof detail,"invalid MBAP: tx=%u expected=%u protocol=%u unit=%u length=%u",
                     (unsigned)be16(head),(unsigned)id,(unsigned)be16(head+2),(unsigned)head[6],len);
            goto done;
        }
        stage="response body";
        if(transfer(fd,body,len-1,0,end))goto io_error;
        if(len==3&&body[0]==0x83){
            snprintf(detail,sizeof detail,"Modbus exception 0x%02x",body[1]);
            permanent=body[1]>=1&&body[1]<=3;
            goto done;
        }
        if(len!=3+count*2||body[0]!=3||body[1]!=count*2){
            snprintf(detail,sizeof detail,"invalid FC03: length=%u function=0x%02x byte-count=%u",len,body[0],body[1]);
            goto done;
        }
        for(unsigned i=0;i<count;i++)words[i]=be16(body+2+i*2);
        ok=1;
        goto done;
io_error:
        snprintf(detail,sizeof detail,"%s: %s",stage,strerror(errno));
done:
        if(fd>=0)close(fd);
        last_request_end=mono();
        if(ok){
            if(verbose)fprintf(stderr,"FC03 0x%04x OK\n",addr);
            return 0;
        }
        fprintf(stderr,"FC03 0x%04x attempt %d/3: %s\n",addr,attempt,detail);
        if(permanent)break;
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
    if(read_regs(ip,port,unit,0xAC41,3,t))return -1;
    if(t[1]!=1||!t[0]||t[2]>t[0]){
        fprintf(stderr,"invalid topology: devices=%u master=%u online=%u\n",(unsigned)t[0],(unsigned)t[1],(unsigned)t[2]);return -1;
    }
    if(read_regs(ip,port,unit,0xAC45,2,g)||
       read_regs(ip,port,unit,0x9E4B,2,p)||read_regs(ip,port,unit,0xA511,2,e)||
       read_regs(ip,port,unit,0xAC41,3,t2)||read_regs(ip,port,unit,0xAC45,2,g2)) return -1;
    if(memcmp(t,t2,sizeof t)||memcmp(g,g2,sizeof g)){fprintf(stderr,"topology changed during sample\n");return -1;}
    double kwh=float32(e);s->power=float32(p);
    s->group=((uint32_t)g[0]<<16)|g[1];s->devices=t[0];s->online=t[2];
    if(!s->group||!isfinite(kwh)||kwh<0||kwh*1000>MAX_WH||
       !isfinite(s->power)||s->power<0||s->power>100000){fprintf(stderr,"invalid solar measurement\n");return -1;}
    s->raw=(int64_t)(kwh*1000+0.5);return 0;
}
/* Optional read-only battery snapshot. The solar sample's final topology
 * check brackets the beginning of this snapshot. Recheck after battery reads
 * and never use partial data or invent charge/discharge direction. */
struct battery {double power;unsigned soc;uint32_t capacity;};
static const char *battery_read(const char *ip,unsigned port,unsigned unit,
                                const struct sample *s,struct battery *b) {
    uint16_t p[2],soc[1],cap[2],t[3],g[2];
    if(s->online!=s->devices)return "incomplete";
    if(read_regs(ip,port,unit,0x9E4D,2,p)||read_regs(ip,port,unit,0x9E4F,1,soc)||
       read_regs(ip,port,unit,0x9E68,2,cap)||
       read_regs(ip,port,unit,0xAC41,3,t)||read_regs(ip,port,unit,0xAC45,2,g))
        return "read-failed";
    if(t[1]!=1||t[0]!=s->devices||t[2]!=s->online||
       (((uint32_t)g[0]<<16)|g[1])!=s->group)return "topology-changed";
    b->power=float32(p);b->soc=soc[0];b->capacity=((uint32_t)cap[0]<<16)|cap[1];
    if(!isfinite(b->power)||fabs(b->power)>100000||b->soc>100||
       !b->capacity||b->capacity>10000000)return "invalid";
    return "ok";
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
    snprintf(tmp,sizeof tmp,"%.900s.tmp.XXXXXX",path);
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
/* Daily baseline is separate from STREAM1; never infer production before the
 * first accepted sample. A rollover is complete only across a short, flat
 * midnight interval. A confirmed raw reset makes the day's total a lower bound. */
struct daily {int64_t start,base;uint32_t group;unsigned devices,resets,partial;};
static int day_bounds(int64_t now,int64_t *start,int64_t *end){
    time_t t=(time_t)now;struct tm tm;
    if(now<1577836800||!localtime_r(&t,&tm))return -1;
    tm.tm_hour=tm.tm_min=tm.tm_sec=0;tm.tm_isdst=-1;
    *start=(int64_t)mktime(&tm);
    tm.tm_mday++;tm.tm_isdst=-1;*end=(int64_t)mktime(&tm);
    return *start<=now&&now<*end&&*end-*start>=82800&&*end-*start<=90000?0:-1;
}
static int daily_load(const char *path,struct daily *d){
    FILE *f=fopen(path,"r");if(!f)return errno==ENOENT?1:-1;
    char extra;int n=fscanf(f,"DAY1 %"SCNd64" %"SCNd64" %"SCNu32" %u %u %u %c",
        &d->start,&d->base,&d->group,&d->devices,&d->resets,&d->partial,&extra);
    int err=ferror(f);fclose(f);
    return n==6&&!err&&d->start>=1577836800&&d->base>=0&&d->base<=MAX_WH&&
        d->group&&d->devices&&d->devices<=65535&&d->partial<=1?0:-1;
}
static int daily_save(const char *path,const struct daily *d){
    char tmp[1024],dir[1024];if(strlen(path)>900)return -1;
    snprintf(tmp,sizeof tmp,"%.900s.tmp.XXXXXX",path);
    int fd=mkstemp(tmp);if(fd<0)return -1;
    FILE *f=fdopen(fd,"w");if(!f){close(fd);unlink(tmp);return -1;}
    int ok=fprintf(f,"DAY1 %"PRId64" %"PRId64" %"PRIu32" %u %u %u\n",
        d->start,d->base,d->group,d->devices,d->resets,d->partial)>0;
    if(fflush(f)||fsync(fd))ok=0;
    if(fclose(f))ok=0;
    if(!ok||rename(tmp,path)){unlink(tmp);return -1;}
    strcpy(dir,path);char *slash=strrchr(dir,'/');
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    fd=open(dir,O_RDONLY);if(fd<0)return -1;
    int result=fsync(fd);close(fd);return result;
}
static int daily_next(struct daily *d,const struct counter *before,const struct counter *c,
                       int64_t start,int64_t now){
    if(d->start&&(d->start>start||d->group!=c->group||d->devices!=c->devices||
       d->base>c->total||d->resets>c->resets))return -1;
    if(d->start==start)return 0;
    /* A flat nearby sample on each side proves no accepted energy increment
     * crosses midnight. Otherwise report only the observed portion. */
    unsigned partial=!(before->group==c->group&&before->devices==c->devices&&
        before->updated>=start-180&&before->updated<start&&now-start<=180&&
        before->total==c->total&&before->resets==c->resets);
    d->start=start;d->base=c->total;d->group=c->group;d->devices=c->devices;
    d->resets=c->resets;d->partial=partial;
    return 1;
}
/* Use an actual tzdata file, or the explicit modern Netherlands DST rule
 * on minimal Toon images with no tzdata. Unrecognized zones disable daily
 * reporting rather than silently treating UTC as local midnight. */
static int daily_timezone(const char *zone){
    char file[256];
    if(!*zone||strlen(zone)>200||zone[0]=='/'||strstr(zone,"..")||
       strspn(zone,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+-/")!=strlen(zone))return -1;
    snprintf(file,sizeof file,"/usr/share/zoneinfo/%s",zone);
    if(access(file,R_OK)==0){
        char tz[258];snprintf(tz,sizeof tz,":%s",file);
        if(setenv("TZ",tz,1))return -1;
    }else if(!strcmp(zone,"Europe/Amsterdam")){
        if(setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1))return -1;
    }else if(!strcmp(zone,"UTC")||!strcmp(zone,"Etc/UTC")){
        if(setenv("TZ","UTC0",1))return -1;
    }else return -1;
    tzset();return 0;
}
/* Atomically replace the small UI snapshot. No fsync: this file is transient
 * and must be placed on RAM-backed /tmp, not used as a durable counter. */
static int snapshot_write(const char *path,const char *json) {
    char tmp[1024];
    if(strlen(path)>900)return -1;
    snprintf(tmp,sizeof tmp,"%.900s.tmp.XXXXXX",path);
    int fd=mkstemp(tmp);
    if(fd<0)return -1;
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);unlink(tmp);return -1;}
    int ok=!fchmod(fd,0644)&&fputs(json,f)>=0&&fputc('\n',f)!=EOF;
    if(fclose(f))ok=0;
    if(!ok||rename(tmp,path)){unlink(tmp);return -1;}
    return 0;
}
/* Configuration is data only. No shell evaluation and no direct UI flash writes.
 * A proposed address is committed only after a complete sample of the same
 * group and member count as the durable counter. */
static int valid_ip(const char *ip) {
    struct in_addr a;
    return inet_pton(AF_INET,ip,&a)==1;
}
/* Explicit installer-created marker, never treat a missing/corrupt host as setup. */
static int read_address(const char *path,char ip[16],int allow_unconfigured) {
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return -1;
    struct stat st;char buf[32];ssize_t n=-1;
    if(!fstat(fd,&st)&&S_ISREG(st.st_mode))n=read(fd,buf,sizeof buf);
    close(fd);
    if(n<=0||n>16)return -1;
    if(buf[n-1]=='\n')n--;
    if(n<=0||n>15||memchr(buf,0,(size_t)n))return -1;
    buf[n]=0;
    if(allow_unconfigured&&!strcmp(buf,"UNCONFIGURED")){ip[0]=0;return 1;}
    if(!valid_ip(buf))return -1;
    memcpy(ip,buf,(size_t)n+1);return 0;
}
static int save_ip(const char *path,const char *ip) {
    char tmp[1024];if(strlen(path)>900)return -1;
    snprintf(tmp,sizeof tmp,"%.900s.tmp.XXXXXX",path);
    int fd=mkstemp(tmp);if(fd<0)return -1;
    char data[20];int n=snprintf(data,sizeof data,"%s\n",ip);
    int ok=n>0&&(size_t)n<sizeof data&&write(fd,data,(size_t)n)==n&&!fsync(fd);
    if(close(fd))ok=0;
    if(!ok||rename(tmp,path)){unlink(tmp);return -1;}
    char dir[1024];strcpy(dir,path);char *slash=strrchr(dir,'/');
    if(slash){if(slash==dir)slash[1]=0;else *slash=0;}else strcpy(dir,".");
    fd=open(dir,O_RDONLY);
    if(fd>=0){if(fsync(fd))fprintf(stderr,"host directory sync failed\n");close(fd);}
    else fprintf(stderr,"host directory sync failed\n");
    return 0;
}
static void settings_report(const char *path,const char *host,const char *requested,const char *status) {
    if(!path)return;
    char json[256];
    snprintf(json,sizeof json,"{\"host\":\"%s\",\"requestedHost\":\"%s\",\"status\":\"%s\"}",host,requested,status);
    if(snapshot_write(path,json))fprintf(stderr,"settings snapshot failed\n");
}
/* Require two consistent readings for initial capacity and material changes.
 * SOC and signed power remain valid while capacity is being confirmed. */
struct capacity_check {uint32_t confirmed,pending;};
static int capacity_consistent(uint32_t a,uint32_t b){
    uint32_t d=a>b?a-b:b-a;
    return d<=100u||d<=a/20u;
}
static int capacity_accept(struct capacity_check *c,uint32_t v){
    if(c->confirmed&&capacity_consistent(c->confirmed,v)){c->confirmed=v;c->pending=0;return 1;}
    if(c->pending&&capacity_consistent(c->pending,v)){c->confirmed=v;c->pending=0;return 1;}
    c->pending=v;return 0;
}
/* RAM-only stderr. Truncate between cycles, so the bound is 16 KiB plus
 * at most one bounded diagnostic cycle; never write a flash logfile. */
static void trim_log(void){
    struct stat st;
    if(!fstat(STDERR_FILENO,&st)&&S_ISREG(st.st_mode)&&st.st_size>=16384){
        fflush(stderr);
        if(!ftruncate(STDERR_FILENO,0))lseek(STDERR_FILENO,0,SEEK_SET);
    }
}
static int frame(int fd,const char *xml){return transfer(fd,(void*)xml,strlen(xml)+1,1,mono()+TIMEOUT);}
/* Read-only native solar discovery. Never announce a meter or publish a
 * value: happ_pwrusage only discovers solar under the existing hdrv_p1 driver.
 * The probe has its own identity and cannot collide with the test publisher. */
#define PROBE_ROOT "a671f811-92cf-4e31-bd05-80c3782a2eb6"
#define PROBE_FRAME_MAX 65536u
#define PROBE_BYTES_MAX 524288u
static int probe_read(int fd,FILE *out,int64_t deadline) {
    char *message=malloc(PROBE_FRAME_MAX+1u);
    if(!message)return -1;
    unsigned used=0,bytes=0,matches=0;
    int overflow=0,failed=0;
    char chunk[1024];
    while(!stop&&bytes<PROBE_BYTES_MAX) {
        if(ready(fd,POLLIN,deadline))break;
        ssize_t n=recv(fd,chunk,sizeof chunk,0);
        if(n<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        if(n<=0)break;
        for(ssize_t i=0;i<n&&bytes<PROBE_BYTES_MAX;i++,bytes++) {
            if(chunk[i]==0) {
                if(!overflow) {
                    message[used]=0;
                    /* The server greeting may precede the first XML frame. */
                    char *xml=strstr(message,"<discovery");
                    if(xml&&strstr(xml,"</discovery>")&&strstr(xml,"hdrv_p1")) {
                        if(fprintf(out,"%s\n",xml)<0){failed=1;break;}
                        matches++;
                    }
                }
                used=0;overflow=0;
            }else if(!overflow) {
                if(used<PROBE_FRAME_MAX)message[used++]=chunk[i];
                else overflow=1;
            }
        }
        if(failed)break;
    }
    free(message);
    if(fflush(out))failed=1;
    return failed?-1:(matches?0:1);
}
static int probe_native(void) {
    int fd=connect4("127.0.0.1",1337);
    if(fd<0){perror("BoxTalk discovery connection");return 1;}
    char msg[512];
    snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:connect\" uuid=\""PROBE_ROOT"\" type=\"urn:schemas-hcb-hae-com:device:hcb-ecoflow-probe:1\" version=\"v\" eofMarker=\"NULL\" sessionKey=\"%ld-%ld\"></discovery>",(long)getpid(),(long)time(NULL));
    if(frame(fd,msg)){close(fd);fprintf(stderr,"Discovery handshake failed\n");return 1;}
    int result=probe_read(fd,stdout,mono()+8000);
    close(fd);
    if(result)fprintf(stderr,"No complete hdrv_p1 discovery captured; this is inconclusive, not proof of absence.\n");
    return result?1:0;
}
/* The legacy QML plugin can write directly to the same loggers. Fail closed
 * when installed and its polling setting cannot be verified. The operator must
 * also restart its GUI after editing the setting; this is a file-level guard. */
static int legacy_disabled(const char *settings_path,const char *app_path) {
    FILE *f=fopen(settings_path,"r");
    if(!f){
        if(errno!=ENOENT)return 0;
        struct stat st;
        return lstat(app_path,&st)<0&&errno==ENOENT;
    }
    char data[4097];size_t n=fread(data,1,sizeof data-1,f);
    int ok=!ferror(f)&&n<sizeof data-1&&!memchr(data,0,n);
    fclose(f);if(!ok)return 0;
    data[n]=0;
    const char *key="\"enablePolling\"";
    char *v=strstr(data,key);
    if(!v||strstr(v+strlen(key),key))return 0;
    v+=strlen(key);
    v+=strspn(v," \t\r\n");
    if(*v++!=':')return 0;
    v+=strspn(v," \t\r\n");
    if(strncmp(v,"\"No\"",4))return 0;
    v+=4;v+=strspn(v," \t\r\n");
    return *v==','||*v=='}';
}
static int native_legacy_disabled(void){
    return legacy_disabled("/mnt/data/tsc/solarpanel_userSettings.json","/qmf/qml/apps/solarPanel");
}
static int native_quantity(int64_t total,int64_t offset,int64_t *value) {
    if(total<0||total>MAX_WH||offset< -MAX_WH||offset>MAX_WH)return -1;
    int64_t n=total+offset;
    if(n<0||n>MAX_WH)return -1;
    *value=n;return 0;
}
static int bxt_publish(int *fd,int64_t total,double power,int native) {
    if(total<0||total>MAX_WH||!isfinite(power)||power<0||power>100000)return -1;
    const char *root=native?NATIVE_ROOT:ROOT,*quantity=native?NATIVE_QUANTITY:DEV,*flow=native?NATIVE_POWER:POWER_DEV;
    const char *kind=native?"hcb-ecoflow-native:1":"hcb-ecoflow-test:1";
    const char *qaddr=native?"ecoflow_native_quantity":"ecoflow_test",*paddr=native?"ecoflow_native_power":"ecoflow_test_power";
    char msg[1024];
    if(*fd>=0){
        char sink[1024];ssize_t n;
        do{n=recv(*fd,sink,sizeof sink,0);}while(n>0);
        if(n==0||(n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)){close(*fd);*fd=-1;}
    }
    if(*fd<0){
        *fd=connect4("127.0.0.1",1337);if(*fd<0)return -1;
        snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:connect\" uuid=\"%s\" type=\"urn:schemas-hcb-hae-com:device:%s\" version=\"v\" eofMarker=\"NULL\" sessionKey=\"%ld-%ld\"></discovery>",root,kind,(long)getpid(),(long)time(NULL));
        if(frame(*fd,msg))goto fail;
    }
    /* No SetRrdDeviceUuid here: changing bindings is a separate, deliberate
     * operator action. Publish only to our own device identities. */
    snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:alive\" uuid=\"%s\" type=\"urn:schemas-hcb-hae-com:device:%s\" version=\"v\"><device uuid=\"%s\" type=\"urn:schemas-hcb-hae-com:device:outputDevice\" intAddr=\"%s\" version=\"1\"><service type=\"ElectricityQuantityMeter\" version=\"(null)\"/></device><device uuid=\"%s\" type=\"urn:schemas-hcb-hae-com:device:outputDevice\" intAddr=\"%s\" version=\"1\"><service type=\"ElectricityFlowMeter\" version=\"(null)\"/></device></discovery>",root,kind,quantity,qaddr,flow,paddr);
    if(frame(*fd,msg))goto fail;
    snprintf(msg,sizeof msg,"<notify uuid=\"%s\" serviceid=\"urn:hcb-hae-com:serviceId:ElectricityQuantityMeter\"><CurrentElectricityQuantity>%"PRId64"</CurrentElectricityQuantity></notify>",quantity,total);
    if(frame(*fd,msg))goto fail;
    snprintf(msg,sizeof msg,"<notify uuid=\"%s\" serviceid=\"urn:hcb-hae-com:serviceId:ElectricityFlowMeter\"><CurrentElectricityFlow>%u</CurrentElectricityFlow></notify>",flow,(unsigned)(power+0.5));
    if(frame(*fd,msg))goto fail;
    return 0;
fail:close(*fd);*fd=-1;return -1;
}
static int number(const char *s,unsigned lo,unsigned hi,unsigned *out){
    char *end;errno=0;unsigned long n=strtoul(s,&end,10);
    if(errno||!*s||*end||n<lo||n>hi)return -1;
    *out=(unsigned)n;return 0;
}
static int ram_path(const char *p){
    size_t n=strlen(p);
    return n>5&&n<=900&&!strncmp(p,"/tmp/",5)&&!strstr(p,"/../")&&
        !strstr(p,"/./")&&p[n-1]!='/'&&strcmp(p+n-3,"/..")&&strcmp(p+n-2,"/.");
}
static int same_path(const char *a,const char *b){return a&&b&&!strcmp(a,b);}
static void usage(void){fprintf(stderr,"Usage: toon-ecoflow (--host IPv4 | --host-file PATH) [--port 502] [--unit 1] [--interval 30] [--request-gap-ms 2000] [--verbose] [--battery] [--snapshot PATH] [--once] [--state PATH [--init]] [--daily-zone ZONE] [--publish-test | --publish-native OFFSET_WH] [--host-file PATH --host-request PATH --settings PATH] [--log PATH] [--startup-delay SEC]\n       toon-ecoflow --probe-native\n");}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--probe-native")){signal(SIGINT,handle_signal);signal(SIGTERM,handle_signal);signal(SIGPIPE,SIG_IGN);return probe_native();}
    if(argc==2 && !strcmp(argv[1],"--version")){puts("toon-ecoflow 0.2.6");return 0;}
    const char *ip=NULL,*path=NULL,*snapshot=NULL,*hostfile=NULL,*request=NULL,*settings=NULL,*log=NULL,*zone=NULL;unsigned port=502,unit=1,interval=30,delay=0;int once=0,init=0,pub=0,battery=0,lock=-1,fd=-1,rc=0;
    int native=0;int64_t offset=0;
    for(int i=1;i<argc;i++){
        const char *a=argv[i];
        if(!strcmp(a,"--once"))once=1;
        else if(!strcmp(a,"--init"))init=1;
        else if(!strcmp(a,"--verbose"))verbose=1;
        else if(!strcmp(a,"--battery"))battery=1;
        else if(!strcmp(a,"--publish-test"))pub=1;
        else if(i+1<argc&&!strcmp(a,"--publish-native")){
            char *end;errno=0;const char *v=argv[++i];long long n=strtoll(v,&end,10);
            if(native||errno||!*v||*end||n< -MAX_WH||n>MAX_WH)goto bad;
            native=1;offset=(int64_t)n;
        }
        else if(i+1<argc&&!strcmp(a,"--host"))ip=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--host-file"))hostfile=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--host-request"))request=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--settings"))settings=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--log"))log=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--startup-delay")){if(number(argv[++i],0,300,&delay))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--daily-zone"))zone=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--state"))path=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--snapshot"))snapshot=argv[++i];
        else if(i+1<argc&&!strcmp(a,"--port")){if(number(argv[++i],1,65535,&port))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--unit")){if(number(argv[++i],1,247,&unit))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--request-gap-ms")){if(number(argv[++i],0,10000,&request_gap_ms))goto bad;}
        else if(i+1<argc&&!strcmp(a,"--interval")){if(number(argv[++i],5,3600,&interval))goto bad;}
        else goto bad;
    }
    char configured[16]="",candidate[16]="";
    int setup=0;
    if(hostfile){
        if(ip||!path||init)goto bad;
        int result=read_address(hostfile,configured,1);
        if(result<0)goto bad;
        setup=result==1;
        if(setup&&(!request||!settings||pub||native))goto bad;
        ip=configured;
    }
    if(!ip||(!setup&&!valid_ip(ip))||((init||pub||native||zone)&&!path)||
       (native&&(pub||init))||
       ((request||settings)&&(!hostfile||!request||!settings))||
       (request&&(!ram_path(request)||!ram_path(settings)))||
       (log&&!ram_path(log))||(snapshot&&!ram_path(snapshot)))goto bad;
    char daypath[1024]="";
    if(zone||setup){if(strlen(path)>890)goto bad;snprintf(daypath,sizeof daypath,"%s.daily",path);}
    const char *files[]={hostfile,request,settings,log,snapshot,path,(zone||setup)?daypath:NULL};
    for(unsigned a=0;a<sizeof files/sizeof files[0];a++)
        for(unsigned b=a+1;b<sizeof files/sizeof files[0];b++)
            if(same_path(files[a],files[b]))goto bad;
    struct counter c={0},durable={0};int64_t checkpoint=0;
    if(path){
        char l[1024];if(strlen(path)>900)goto bad;
        snprintf(l,sizeof l,"%s.lock",path);lock=open(l,O_CREAT|O_RDWR,0600);
        if(lock<0||flock(lock,LOCK_EX|LOCK_NB)){fprintf(stderr,"state lock failed\n");return 2;}
        int result=load(path,&c);
        /* Only an explicit unconfigured installation can establish a first
         * baseline. Existing daily data or a dangling state link is a red flag. */
        struct stat st;
        int setup_missing=setup&&result==1&&lstat(path,&st)<0&&errno==ENOENT&&
                          lstat(daypath,&st)<0&&errno==ENOENT;
        if((result==1&&!init&&!setup_missing)||result<0||(result==0&&init)){fprintf(stderr,"state missing/corrupt or already initialized; refusing\n");return 2;}
        durable=c;checkpoint=mono();
        if(native){int64_t initial_native;
            if(!native_legacy_disabled()){
                fprintf(stderr,"native publication refused: legacy Solar Panel polling not verified disabled\n");return 2;
            }
            if(!durable.group||native_quantity(durable.total,offset,&initial_native)){
                fprintf(stderr,"native publication requires existing checkpoint and valid fixed offset\n");return 2;
            }
        }
    }
    signal(SIGINT,handle_signal);signal(SIGTERM,handle_signal);signal(SIGPIPE,SIG_IGN);
    if(log){
        int lfd=open(log,O_WRONLY|O_CREAT|O_APPEND|O_NOFOLLOW,0600);
        if(lfd<0||dup2(lfd,STDERR_FILENO)<0){if(lfd>=0)close(lfd);return 2;}
        if(lfd!=STDERR_FILENO)close(lfd);
        trim_log();
        fprintf(stderr,"service started; host=%s, startup delay=%u seconds\n",ip,delay);
    }
    struct daily day={0};int day_enabled=0;
    if(zone&&*zone){
        if(daily_timezone(zone)||daily_load(daypath,&day)<0)fprintf(stderr,"daily timezone or checkpoint invalid; daily reporting disabled\n");
        else day_enabled=1;
    }
    struct capacity_check capcheck={0,0};
    settings_report(settings,ip,"",setup?"unconfigured":"ready");
    for(unsigned t=0;t<delay&&!stop;t++)sleep(1);
    if(stop)return 0;
    do{
        if(log)trim_log();
        int changing=0;
        if(request&&access(request,F_OK)==0){
            int valid=read_address(request,candidate,0)==0;
            unlink(request);
            if(!valid)settings_report(settings,ip,"","invalid-address");
            else if(!strcmp(candidate,ip))settings_report(settings,ip,candidate,"saved");
            else {changing=1;settings_report(settings,ip,candidate,"checking");}
        }
        struct sample s={0};char json[1024];
        int read_result=(!changing&&!*ip)?-1:sample_read(changing?candidate:ip,port,unit,&s);
        int64_t now=(int64_t)time(NULL);
        if(changing){
            const char *change_status="unreachable";
            if(!read_result){
                if(c.group&&(s.group!=c.group||s.devices!=c.devices))change_status="different-group";
                else if(s.online!=s.devices)change_status="incomplete";
                else if(now<=0)change_status="save-failed";
                else{
                    /* First setup is a two-file transaction: establish a
                     * durable group-bound baseline BEFORE saving the address.
                     * If interrupted, the marker plus checkpoint allows only
                     * the same group to finish setup after restart. */
                    int ready=1;
                    if(!c.group){
                        struct counter initial={0};
                        advance(&initial,&s,now);
                        if(save(path,&initial)){
                            ready=0;stop=1; /* disk may have committed; reload before retry */
                        }else {c=initial;durable=initial;checkpoint=mono();}
                    }
                    if(!ready||save_ip(hostfile,candidate))change_status="save-failed";
                    else{
                        memcpy(configured,candidate,strlen(candidate)+1);
                        capcheck.pending=0;capcheck.confirmed=0;
                        change_status="saved";
                    }
                }
            }
            settings_report(settings,ip,candidate,change_status);
            fprintf(stderr,"host change %s: %s\n",candidate,change_status);
            if(strcmp(change_status,"saved"))read_result=-1;
        }
        if(read_result||now<=0){
            c.pending=0;capcheck.pending=0;snprintf(json,sizeof json,"{\"schemaVersion\":1,\"sampledAt\":%"PRId64",\"result\":\"error\",\"status\":\"%s\"}",now,*ip?"read-failed":"unconfigured");rc=1;
        }else{
            struct counter before=c;
            const char *status=advance(&c,&s,now);
            int ok=accepted(status);int persisted=1;
            if(path&&ok&&(!durable.group||c.resets!=durable.resets||
                 (c.total!=durable.total&&mono()-checkpoint>=300000))){
                if(save(path,&c)){persisted=0;fprintf(stderr,"checkpoint failed; publication held\n");}
                else{durable=c;checkpoint=mono();}
            }
            char daily_json[256]="";
            if(day_enabled&&ok&&persisted){
                int64_t start=0,end=0;
                if(!day_bounds(now,&start,&end)){
                    struct daily next=day;
                    int changed=daily_next(&next,&before,&c,start,now);
                    if(changed>0){
                        /* Commit lifetime first so daily baseline is never ahead
                         * of the recoverable lifetime state. */
                        if(c.total!=durable.total||!durable.group){
                            if(save(path,&c))changed=-1;
                            else {durable=c;checkpoint=mono();}
                        }
                        if(changed>0&&daily_save(daypath,&next))changed=-1;
                        if(changed>0)day=next;
                    }
                    if(changed>=0)snprintf(daily_json,sizeof daily_json,
                        ",\"daily\":{\"start\":%"PRId64",\"end\":%"PRId64",\"wh\":%"PRId64",\"partial\":%s}",
                        start,end,c.total-day.base,(day.partial||day.resets!=c.resets)?"true":"false");
                    else fprintf(stderr,"daily checkpoint unavailable\n");
                }
            }
            int64_t native_total=0;
            int published=pub&&ok&&persisted&&durable.group&& !bxt_publish(&fd,durable.total,s.power,0);
            int legacy_ok=!native||native_legacy_disabled();
            if(!legacy_ok)fprintf(stderr,"native publication held: legacy Solar Panel polling not verified disabled\n");
            int native_published=native&&legacy_ok&&ok&&persisted&&durable.group&&
                !native_quantity(durable.total,offset,&native_total)&&!bxt_publish(&fd,native_total,s.power,1);
            char native_json[96]="";
            if(native)snprintf(native_json,sizeof native_json,",\"publishedNative\":%s",
                               native_published?"true":"false");
            struct battery b={0.0,0,0};const char *bs=NULL;
            char battery_json[320]="";
            if(battery)bs=battery_read(ip,port,unit,&s,&b);
            if(bs){
                int64_t battery_time=(int64_t)time(NULL);
                if(!strcmp(bs,"ok")){
                    int confirmed=once||capacity_accept(&capcheck,b.capacity);
                    uint32_t stored=(uint32_t)(((uint64_t)b.capacity*b.soc+50)/100);
                    if(confirmed) snprintf(battery_json,sizeof battery_json,",\"battery\":{\"status\":\"ok\",\"sampledAt\":%"PRId64",\"powerW\":%.3f,\"socPercent\":%u,\"fullCapacityWh\":%"PRIu32",\"estimatedStoredWh\":%"PRIu32"}",battery_time,b.power,b.soc,b.capacity,stored);
                    else{
                        fprintf(stderr,"capacity awaiting confirmation: %"PRIu32" Wh\n",b.capacity);
                        snprintf(battery_json,sizeof battery_json,",\"battery\":{\"status\":\"ok\",\"sampledAt\":%"PRId64",\"powerW\":%.3f,\"socPercent\":%u,\"fullCapacityWh\":null,\"estimatedStoredWh\":null,\"capacityStatus\":\"unconfirmed\"}",battery_time,b.power,b.soc);
                    }
                }else {capcheck.pending=0;snprintf(battery_json,sizeof battery_json,",\"battery\":{\"status\":\"%s\",\"sampledAt\":%"PRId64",\"powerW\":null,\"socPercent\":null,\"fullCapacityWh\":null,\"estimatedStoredWh\":null}",bs,battery_time);}
            }
            snprintf(json,sizeof json,"{\"schemaVersion\":1,\"sampledAt\":%"PRId64",\"result\":\"ok\",\"groupId\":%"PRIu32",\"deviceCount\":%u,\"onlineCount\":%u,\"pvPowerW\":%.3f,\"rawSolarWh\":%"PRId64",\"adjustedSolarWh\":%"PRId64",\"status\":\"%s\",\"resetCount\":%u,\"publishedTest\":%s%s%s%s}",
                now,s.group,s.devices,s.online,s.power,s.raw,c.total,status,c.resets,published?"true":"false",battery_json,daily_json,native_json);
            rc=ok&&persisted&&(!pub||published)&&(!native||native_published)?0:1;
        }
        if(log)fprintf(stderr,"%s\n",json);
        puts(json);fflush(stdout);
        if(snapshot&&snapshot_write(snapshot,json)){fprintf(stderr,"snapshot write failed\n");rc=1;}
        if(once||stop)break;
        for(unsigned t=0;t<interval&&!stop;t++)sleep(1);
    }while(!stop);
    if(fd>=0){char bye[160];snprintf(bye,sizeof bye,"<discovery nts=\"ssdp:byebye\" uuid=\"%s\"></discovery>",native?NATIVE_ROOT:ROOT);frame(fd,bye);close(fd);}
    if(lock>=0)close(lock);
    return rc;
bad:usage();return 2;
}
