/* SPDX-License-Identifier: MIT
 * BoxTalk experiment. Optional measured query replies; no direct RRD calls; explicitly opted-in solar assignment trial.
 * Discovery CAN change persistent Toon device configuration.
 */
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#endif
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* SIGPIPE is ignored in main; Darwin may not expose MSG_NOSIGNAL. */
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#include "sample.h"

#define ROOT "00000000-ec0f-4000-8000-000000000001"
#define PARENT "00000000-ec0f-4000-8000-000000000002"
#define EXPORT "00000000-ec0f-4000-8000-000000000003"
#define DEV "urn:schemas-hcb-hae-com:device:"
#define SVC "urn:hcb-hae-com:serviceId:"
#define NS "urn:hcb-hae-com:service:"
#define CAP 65536
#define LIMIT (2u*1024u*1024u)
static volatile sig_atomic_t stopped;
static void halt(int sig){(void)sig;stopped=1;}
static const char alive[] =
 "<discovery nts=\"ssdp:alive\" uuid=\""ROOT"\" type=\""DEV"hdrv_zwave\" version=\"v\">"
 "<device uuid=\""PARENT"\" type=\""DEV"ZMNHXD1\" intAddr=\"lab_solar\" version=\"1\">"
 "<service type=\"ConnectedState\" version=\"(null)\"/>"
 "<service type=\"ManufacturerSpecific\" version=\"(null)\"/>"
 "<service type=\"Version\" version=\"(null)\"/>"
 "<service type=\"Configuration\" version=\"(null)\"/>"
 "<service type=\"Meter\" version=\"(null)\"/>"
 "<service type=\"ElectricityFlowMeter\" version=\"(null)\"/>"
 "<service type=\"ElectricityQuantityMeter\" version=\"(null)\"/></device>"
 "<device uuid=\""EXPORT"\" type=\""DEV"ZMNHXD1_export\" intAddr=\"lab_solar.export\" parent=\""PARENT"\" version=\"1\">"
 "<service type=\"Meter\" version=\"(null)\"/>"
 "<service type=\"ElectricityFlowMeter\" version=\"(null)\"/>"
 "<service type=\"ElectricityQuantityMeter\" version=\"(null)\"/></device></discovery>";
static int safe_id(const char *s){
    if(!*s)return 0;
    for(;*s;s++)if(!isalnum((unsigned char)*s)&&!strchr("._:-",*s))return 0;
    return 1;
}
/* Parse ONLY the bounded native request subset. No namespace expansion,
 * entities, DTD, nested parameters or arbitrary XML serialization. */
static const char *space(const char *p){while(isspace((unsigned char)*p))p++;return p;}
static int attr(const char *p,const char *end,const char *key,char *out,size_t cap){
    int found=0;
    size_t k=strlen(key);
    out[0]=0;
    while(p<end){
        p=space(p);
        if(p>=end||*p=='/')break;
        const char *name=p;
        while(p<end&&(isalnum((unsigned char)*p)||strchr("_:-.",*p)))p++;
        if(p==name)return -1;
        size_t len=(size_t)(p-name);
        p=space(p);
        if(p>=end||*p++!='=')return -1;
        p=space(p);
        if(p>=end||(*p!='"'&&*p!='\''))return -1;
        char quote=*p++;
        const char *v=p;
        while(p<end&&*p!=quote)p++;
        if(p>=end)return -1;
        if(len==k&&!memcmp(name,key,k)){
            size_t n=(size_t)(p-v);
            if(found||n>=cap)return -1;
            memcpy(out,v,n);out[n]=0;found=1;
        }
        p++;
    }
    return found;
}
/* Discovery compatibility can make us a ConfigProvider listener for the
 * real Z-Wave package. Never process or log its configuration payload. */
static int config_provider_frame(const char *xml){
    const char *p=space(xml);
    if(strncmp(p,"<action ",8)&&strncmp(p,"<query ",7)&&
       strncmp(p,"<notify ",8))return 0;
    p=strchr(p,' ');
    const char *end=strchr(p,'>');
    char service[128];
    return end&&attr(p,end,"serviceid",service,sizeof service)==1&&
        !strcmp(service,SVC"ConfigProvider");
}
struct param {char name[32],value[64];};
static int params(const char *p,const char *end,struct param a[6]){
    int n=0;
    while((p=space(p))<end){
        if(n==6||*p++!='<')return -1;
        const char *s=p;
        while(p<end&&isalnum((unsigned char)*p))p++;
        size_t len=(size_t)(p-s);
        if(!len||len>=sizeof a[0].name||p>=end||*p++!='>')return -1;
        memcpy(a[n].name,s,len);a[n].name[len]=0;
        for(int i=0;i<n;i++)if(!strcmp(a[i].name,a[n].name))return -1;
        s=p;while(p<end&&*p!='<')p++;
        size_t v=(size_t)(p-s);
        if(v>=sizeof a[0].value||p>=end)return -1;
        memcpy(a[n].value,s,v);a[n].value[v]=0;
        char close[40];int count=snprintf(close,sizeof close,"</%s>",a[n].name);
        if(count<0||(size_t)(end-p)<(size_t)count||strncmp(p,close,(size_t)count))return -1;
        p+=count;n++;
    }
    return n;
}
static const char *get(struct param a[6],int n,const char *key){
    for(int i=0;i<n;i++)if(!strcmp(a[i].name,key))return a[i].value;
    return "";
}
static int eq(struct param a[6],int n,const char *k,const char *v){return !strcmp(get(a,n,k),v);}
/* Native async requests include an inner requestId and timeout in addition
 * to operation parameters. They do not change the operation's semantics.
 * The native hbxt_setMsgRequestID_nd writes both locations in responses. */
static int metadata(struct param a[6],int count,const char *id){
    int kept=0;
    for(int i=0;i<count;i++){
        if(!strcmp(a[i].name,"requestId")){
            if(!*id||!safe_id(a[i].value)||strcmp(a[i].value,id))return -1;
        }else if(!strcmp(a[i].name,"timeout")){
            const char *p=a[i].value;
            if(!*p||strlen(p)>5)return -1;
            for(;*p;p++)if(!isdigit((unsigned char)*p))return -1;
            if(!strtoul(a[i].value,NULL,10))return -1;
        }else{
            if(kept!=i)a[kept]=a[i];
            kept++;
        }
    }
    return kept;
}
/* Return 1: reply, 0: ignore, -1: malformed targeted request, 2: intentionally
 * withheld measurement. Only the exact hdrv_p1 sender and our IDs qualify. */
enum meter_request { METER_NONE=0, METER_IMPORT_WH=1, METER_EXPORT_WH=2, METER_FLOW=4 };
static int respond(const char *xml,const char *driver,char *out,size_t cap,const struct meter_sample *sample,
                   unsigned *meter){
    if(meter)*meter=METER_NONE;
    const char *p=space(xml);
    const char *kind=NULL;
    if(!strncmp(p,"<query ",7)){kind="query";p+=7;}
    else if(!strncmp(p,"<action ",8)){kind="action";p+=8;}
    else return 0;
    const char *end=strchr(p,'>');
    if(!end)return 0;
    char sender[128],dest[64],cls[24],service[128],id[128];
    if(attr(p,end,"uuid",sender,sizeof sender)!=1||strcmp(sender,driver)||
       attr(p,end,"destuuid",dest,sizeof dest)!=1||
       (strcmp(dest,PARENT)&&strcmp(dest,EXPORT)))return 0;
    if(strstr(xml,"<!")||strstr(xml,"&")||
       attr(p,end,"class",cls,sizeof cls)!=1||strcmp(cls,"invoke")||
       attr(p,end,"serviceid",service,sizeof service)!=1||
       strncmp(service,SVC,strlen(SVC))||
       attr(p,end,"requestid",id,sizeof id)<0||(*id&&!safe_id(id)))return -1;
    const char *svc=service+strlen(SVC);
    if(!safe_id(svc))return -1;
    p=space(end+1);
    if(strncmp(p,"<u:",3))return -1;
    p+=3;
    const char *s=p;
    while(isalnum((unsigned char)*p))p++;
    char op[64];
    size_t n=(size_t)(p-s);
    if(!n||n>=sizeof op)return -1;
    memcpy(op,s,n);op[n]=0;
    end=strchr(p,'>');
    if(!end)return -1;
    char ns[128],expected[128];
    snprintf(expected,sizeof expected,NS"%s:1",svc);
    if(attr(p,end,"xmlns:u",ns,sizeof ns)!=1||strcmp(ns,expected))return -1;
    struct param a[6];
    int count=0;
    if(end[-1]=='/')p=end+1;
    else{
        char close[80];
        snprintf(close,sizeof close,"</u:%s>",op);
        const char *closep=strstr(end+1,close);
        if(!closep||(count=params(end+1,closep,a))<0)return -1;
        p=closep+strlen(close);
    }
    char closekind[16];
    snprintf(closekind,sizeof closekind,"</%s>",kind);
    p=space(p);
    if(strncmp(p,closekind,strlen(closekind))||*space(p+strlen(closekind)))return -1;
    int raw_count=count;
    count=metadata(a,count,id);
    if(count<0)return -1;
    const char *body=NULL;
    char measured[128];
    if(!strcmp(kind,"query")&&!strcmp(op,"QueryStateVariable")){
        if(!strcmp(svc,"ConnectedState")&&!strcmp(dest,PARENT)&&count==1&&eq(a,count,"varName","IsConnected"))
            body="<IsConnected>1</IsConnected>";
        else if(!strcmp(svc,"ElectricityFlowMeter")||!strcmp(svc,"ElectricityQuantityMeter")){
            if(!sample)return 2;
            if(count!=1||!*id)return -1;
            if(!strcmp(svc,"ElectricityFlowMeter")&&eq(a,count,"varName","CurrentElectricityFlow"))
                snprintf(measured,sizeof measured,"<CurrentElectricityFlow>%.3f</CurrentElectricityFlow>",
                         !strcmp(dest,EXPORT)?sample->watts:0.0);
            else if(!strcmp(svc,"ElectricityQuantityMeter")&&eq(a,count,"varName","CurrentElectricityQuantity"))
                snprintf(measured,sizeof measured,"<CurrentElectricityQuantity>%"PRId64"</CurrentElectricityQuantity>",
                         !strcmp(dest,EXPORT)?sample->wh:INT64_C(0));
            else return -1;
            body=measured;
        }
    }else if(!strcmp(kind,"action")){
        if(!strcmp(svc,"Meter")&&!strcmp(op,"MeterGet")){
            /* The captured native action has no request ID and only scale.
             * It completes via state-variable notifications, not a response. */
            if(meter){
                if(*id||count!=1||raw_count!=1)return -1;
                if(eq(a,count,"scale","2"))*meter=METER_FLOW;
                else if(eq(a,count,"scale","0"))
                    *meter=!strcmp(dest,EXPORT)?METER_EXPORT_WH:METER_IMPORT_WH;
                else return -1;
            }
            return 2;
        }
        if(strcmp(dest,PARENT))return 0;
        if(!strcmp(svc,"ManufacturerSpecific")&&!strcmp(op,"DeviceSpecificGet")&&count==1){
            if(eq(a,count,"deviceIdType","0"))body="<deviceId>000000</deviceId>";
            else if(eq(a,count,"deviceIdType","1"))body="<deviceId>LAB-ONLY</deviceId>";
        }else if(!strcmp(svc,"Version")&&!strcmp(op,"VersionGet")&&!count)
            body="<firmware0Version>8</firmware0Version><firmware0SubVersion>0</firmware0SubVersion>";
        else if(!strcmp(svc,"Configuration")&&!strcmp(op,"SetConfigurationInt")&&count==3&&
                ((eq(a,count,"paramNumber","40")&&eq(a,count,"value","10")&&eq(a,count,"size","1"))||
                 (eq(a,count,"paramNumber","42")&&eq(a,count,"value","600")&&eq(a,count,"size","2"))))
            body=""; /* acknowledge only; no actual hardware configuration */
    }
    if(!body)return 0;
    int z=snprintf(out,cap,"<%s class=\"response\" uuid=\"%s\" destuuid=\"%s\" serviceid=\"%s\"%s%s%s>"
                   "<u:%sResponse xmlns:u=\"%s\">%s%s%s%s</u:%sResponse></%s>",
                   kind,dest,driver,service,*id?" requestid=\"":"",id,*id?"\"":"",
                   op,expected,body,*id?"<requestId>":"",id,*id?"</requestId>":"",op,kind);
    return z<0||(size_t)z>=cap?-1:1;
}
static int64_t now_ms(void){
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t))return -1;
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int transmit(int fd,const char *s){
    size_t left=strlen(s)+1;
    int64_t end=now_ms()+2000;
    while(left){
        int64_t rem=end-now_ms();
        if(rem<=0)return -1;
        struct pollfd p={fd,POLLOUT,0};
        if(poll(&p,1,(int)rem)<=0||!(p.revents&POLLOUT))return -1;
        ssize_t n=send(fd,s,left,MSG_NOSIGNAL);
        if(n<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        if(n<=0)return -1;
        s+=n;left-=(size_t)n;
    }
    return 0;
}
static int connect_local(void){
    struct sockaddr_in a;
    memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_port=htons(1337);
    a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0)return -1;
    if(fcntl(fd,F_SETFL,O_NONBLOCK)<0)goto fail;
    if(connect(fd,(struct sockaddr*)&a,sizeof a)<0){
        if(errno!=EINPROGRESS)goto fail;
        struct pollfd p={fd,POLLOUT,0};int error=0;socklen_t len=sizeof error;
        if(poll(&p,1,2000)<=0||getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&len)||error)goto fail;
    }
    return fd;
fail:close(fd);return -1;
}
#include "assignment.h"
/* A native scale-2 report updates both channels: export magnitude and
 * zero import. Scale-0 reports update the requested channel in Wh.
 * No action response: hdrv_p1 sends MeterGet without request correlation. */
static int meter_notify(int fd,unsigned request,const struct meter_sample *sample){
    char msg[256];
    if(request&METER_FLOW){
        snprintf(msg,sizeof msg,"<notify uuid=\""EXPORT"\" serviceid=\""SVC"ElectricityFlowMeter\">"
            "<CurrentElectricityFlow>%.3f</CurrentElectricityFlow></notify>",sample->watts);
        printf("METER TX %s\n",msg);if(transmit(fd,msg))return -1;
        snprintf(msg,sizeof msg,"<notify uuid=\""PARENT"\" serviceid=\""SVC"ElectricityFlowMeter\">"
            "<CurrentElectricityFlow>0.000</CurrentElectricityFlow></notify>");
        printf("METER TX %s\n",msg);if(transmit(fd,msg))return -1;
    }
    const unsigned quantities[]={METER_IMPORT_WH,METER_EXPORT_WH};
    for(unsigned i=0;i<2;i++)if(request&quantities[i]){
        snprintf(msg,sizeof msg,"<notify uuid=\"%s\" serviceid=\""SVC"ElectricityQuantityMeter\">"
            "<CurrentElectricityQuantity>%"PRId64"</CurrentElectricityQuantity></notify>",
            i?EXPORT:PARENT,i?sample->wh:INT64_C(0));
        printf("METER TX %s\n",msg);if(transmit(fd,msg))return -1;
    }
    fflush(stdout);return 0;
}
#ifndef DIAGNOSTIC_STEP_MS
#define DIAGNOSTIC_STEP_MS 10000
#endif
/* Synthetic readings are an in-memory wire-only override. Never replace
 * the real sample used for freshness, topology or monotonicity checks. */
static int diagnostic_ok(const struct meter_sample *initial,const struct meter_sample *actual){
    if(actual->watts!=0.0||actual->wh!=initial->wh||actual->resets!=initial->resets||
       !sample_follows(initial,actual)){
        fprintf(stderr,"DIAGNOSTIC refused: real solar/topology/counter changed\n");return 0;
    }
    return 1;
}
static struct meter_sample diagnostic_wire(const struct meter_sample *actual,int64_t baseline,int verified,int stepped){
    struct meter_sample wire=*actual;
    wire.wh=baseline+stepped;
    /* hdrv_p1 drm_handleElecFlow clamps solar <= 6 W to zero. */
    wire.watts=verified?10.0:0.0;
    return wire;
}
static int live(unsigned seconds,int measurements,int assign,int async_meter,int64_t diagnostic_base){
    struct assignment a={{0},0,0};
    if(assign&&!assignment_disk(&a,1))return 1;
    struct meter_sample sample={0,0,0,0,0,0.0};
    if(measurements&&(!unassigned()||load_sample(&sample)))return 1;
    const int diagnostic=diagnostic_base>=0;
    const struct meter_sample initial=sample;
    int64_t step_at=0;
    int stepped=0;
    if(diagnostic){
        if(!diagnostic_ok(&initial,&sample))return 1;
        printf("DIAGNOSTIC: synthetic export only; operator-verified native baseline=%"PRId64" Wh; one +1 Wh step; actual=%"PRId64" Wh\n",diagnostic_base,sample.wh);
        fflush(stdout);
    }
    char host[100],driver[128],msg[1024],response[1024],chunk[2048];
    if(gethostname(host,sizeof host)||!memchr(host,0,sizeof host)||!safe_id(host))return 1;
    snprintf(driver,sizeof driver,"%s:hdrv_p1",host);
    int fd=connect_local();
    if(fd<0){fprintf(stderr,"Cannot connect to local BoxTalk\n");return 1;}
    char *frame=malloc(CAP+1);
    if(!frame){close(fd);return 1;}
    snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:connect\" uuid=\""ROOT"\" type=\""DEV"hdrv_zwave\" version=\"v\" eofMarker=\"NULL\" sessionKey=\"%ld-%ld\"></discovery>",(long)getpid(),(long)time(NULL));
    int rc=1,announced=0,overflow=0,first=1;
    size_t used=0,received=0;
    unsigned requests=0,replies=0,withheld=0,pending=0,completed=0;
    if(transmit(fd,msg))goto done;
    /* Observe existing discovery first. Do not announce if any of our UUIDs
     * is already present on this hub. No reconnects, no repeated discovery. */
    int64_t start=now_ms(),until=start+3000,deadline=until+(int64_t)seconds*1000;
    int64_t control_deadline=0,guard_at=0,notify_at=0;
    int64_t recheck_at=0,recheck_deadline=0;
    int step_verified=0,recheck_for_step=0;
    for(;;){
        if(stopped||received>=LIMIT)break;
        int64_t t=now_ms();
        if(t<0||t>=deadline)break;
        if(assign&&t>=guard_at){
            if(!assignment_disk(&a,0))goto done;
            guard_at=t+1000;
        }
        if(assign&&a.phase>0&&a.phase<4&&t>=control_deadline){
            fprintf(stderr,"Assignment response timed out; inspect actual sensor configuration\n");goto done;
        }
        /* hdrv_p1 saves configuration after a five-second debounce. Its
         * immediate assignment acknowledgement can precede device removal.
         * Re-read the live assignment, never automatically reassign it. */
        if(assign&&a.phase==4){
            if(recheck_deadline&&t>=recheck_deadline){
                fprintf(stderr,"LIFECYCLE: assignment readback timed out\n");goto done;
            }
            if(!recheck_deadline&&(t>=recheck_at||
               (diagnostic&&step_at&&!stepped&&t>=step_at&&!step_verified))){
                if(control_send(fd,driver,"GetSensorConfiguration",""))goto done;
                recheck_for_step=diagnostic&&step_at&&!stepped&&t>=step_at;
                recheck_deadline=t+5000;
            }
        }
        if(async_meter&&a.phase==4&&!recheck_deadline&&
           (pending||(diagnostic&&step_at&&!stepped&&t>=step_at))){
            unsigned report=pending;
            int advance=diagnostic&&step_at&&!stepped&&t>=step_at;
            if(advance)report|=METER_EXPORT_WH;
            struct meter_sample next={0,0,0,0,0,0.0};
            if(!assignment_disk(&a,0)||load_sample(&next)||!sample_follows(&sample,&next)){
                fprintf(stderr,"MeterGet completion refused: sample or configuration changed\n");goto done;
            }
            sample=next;
            if(diagnostic&&!diagnostic_ok(&initial,&sample))goto done;
            struct meter_sample wire=sample;
            if(diagnostic)wire=diagnostic_wire(&sample,diagnostic_base,1,stepped||advance);
            if(meter_notify(fd,report,&wire))goto done;
            if(diagnostic&&(report&METER_EXPORT_WH)){
                if(advance){
                    stepped=1;
                    printf("DIAGNOSTIC STEP sent: %"PRId64" Wh (single increment)\n",wire.wh);
                }else if(!step_at){
                    step_at=now_ms()+DIAGNOSTIC_STEP_MS;
                    printf("DIAGNOSTIC BASELINE sent: %"PRId64" Wh\n",wire.wh);
                }
                fflush(stdout);
            }
            pending=0;completed++;
        }
        if(assign&&!async_meter&&a.phase==4&&!recheck_deadline&&t>=notify_at){
            struct meter_sample next={0,0,0,0,0,0.0};
            if(!assignment_disk(&a,0)||load_sample(&next)||!sample_follows(&sample,&next))goto done;
            sample=next;
            /* Actual export only; the engine owns solar routing and history. */
            snprintf(msg,sizeof msg,"<notify uuid=\""EXPORT"\" serviceid=\""SVC"ElectricityFlowMeter\">"
               "<CurrentElectricityFlow>%.3f</CurrentElectricityFlow></notify>",sample.watts);
            printf("SOLAR TX %s\n",msg);if(transmit(fd,msg))goto done;
            snprintf(msg,sizeof msg,"<notify uuid=\""EXPORT"\" serviceid=\""SVC"ElectricityQuantityMeter\">"
               "<CurrentElectricityQuantity>%"PRId64"</CurrentElectricityQuantity></notify>",sample.wh);
            printf("SOLAR TX %s\n",msg);if(transmit(fd,msg))goto done;
            fflush(stdout);notify_at=t+30000;
        }
        if(!announced&&t>=until){
            if(measurements&&(!unassigned()||load_sample(&sample)))goto done;
            if(diagnostic&&!diagnostic_ok(&initial,&sample))goto done;
            if(transmit(fd,alive))goto done;
            announced=1;puts(async_meter?"ANNOUNCED: measured queries and guarded asynchronous MeterGet":measurements?"ANNOUNCED: measured query replies only":"ANNOUNCED: registration-only; no energy samples");fflush(stdout);
        }
        struct pollfd p={fd,POLLIN,0};int n=poll(&p,1,200);
        if(n<0&&errno==EINTR)continue;
        if(n<0)goto done;
        if(!n)continue;
        if(!(p.revents&POLLIN))goto done;
        ssize_t r=recv(fd,chunk,sizeof chunk,0);
        if(r<0&&(errno==EAGAIN||errno==EINTR))continue;
        if(r<=0)goto done;
        for(ssize_t i=0;i<r;i++){
            received++;
            if(chunk[i]){
                if(used<CAP&&!overflow)frame[used++]=chunk[i];else overflow=1;
                continue;
            }
            if(overflow){fprintf(stderr,"Oversized frame; aborting\n");goto done;}
            frame[used]=0;
            const char *xml=frame;
            if(first){const char *x=strchr(frame,'<');if(x)xml=x;first=0;}
            if(!announced&&(strstr(xml,ROOT)||strstr(xml,PARENT)||strstr(xml,EXPORT))){
                fprintf(stderr,"Existing probe identity found; refusing discovery\n");goto done;
            }
            if(config_provider_frame(xml)){
                puts("IGNORED: ConfigProvider message (no config processed or logged)");
                fflush(stdout);
                used=0;
                continue;
            }
            if(announced){
                if(assign&&a.phase>0&&a.phase<4){
                    int step=assignment_step(fd,xml,driver,&a);
                    if(step<0){fprintf(stderr,"Assignment verification failed; inspect actual sensor configuration\n");goto done;}
                    if(step>0){
                        control_deadline=now_ms()+15000;
                        if(a.phase==4)recheck_at=now_ms()+6000;
                    }
                }
                if(assign&&a.phase==4&&recheck_deadline){
                    char body[4096];
                    int r=control_body(xml,driver,body,sizeof body);
                    if(r){
                        if(r<0||!config_matches(body,&a,1)||!assignment_disk(&a,0)){
                            fprintf(stderr,"LIFECYCLE: virtual solar assignment lost or changed; stopping\n");goto done;
                        }
                        if(recheck_for_step)step_verified=1;
                        recheck_deadline=0;
                        recheck_at=now_ms()+6000;
                        puts("LIFECYCLE VERIFIED: live solar and physical P1 assignments retained");
                        fflush(stdout);
                    }
                }
                unsigned meter=0;
                int result=respond(xml,driver,response,sizeof response,NULL,async_meter?&meter:NULL);
                if(measurements&&!recheck_deadline&&result==2&&!strncmp(space(xml),"<query ",7)){
                    struct meter_sample next={0,0,0,0,0,0.0};
                    if(!(assign?assignment_disk(&a,0):unassigned())||load_sample(&next)||!sample_follows(&sample,&next)){
                        fprintf(stderr,"Measurement unavailable or changed identity; ending trial\n");goto done;
                    }
                    sample=next;
                    if(diagnostic&&!diagnostic_ok(&initial,&sample))goto done;
                    struct meter_sample wire=sample;
                    if(diagnostic)wire=diagnostic_wire(&sample,diagnostic_base,a.phase==4,stepped);
                    result=respond(xml,driver,response,sizeof response,&wire,NULL);
                }
                if(strstr(xml,PARENT)||strstr(xml,EXPORT)){
                    /* Only record bounded traffic involving the lab IDs. */
                    if(++requests>128){fprintf(stderr,"Request budget exceeded\n");goto done;}
                    printf("RX %s\n",xml);
                    if(result==1){
                        printf("TX %s\n",response);
                        if(transmit(fd,response))goto done;
                        replies++;
                        if(assign&&a.phase==0){
                            /* Four distinct measured replies: both channels and
                             * both units from the observed initialization. */
                            if(strstr(response,"<CurrentElectricityFlow>"))
                                a.queries|=strstr(response,"uuid=\""PARENT"\"")?1u:4u;
                            if(strstr(response,"<CurrentElectricityQuantity>"))
                                a.queries|=strstr(response,"uuid=\""PARENT"\"")?2u:8u;
                            if(a.queries==15u){
                                if(!assignment_disk(&a,0))goto done;
                                a.phase=1;control_deadline=now_ms()+15000;
                                if(control_send(fd,driver,"GetSensorConfiguration",""))goto done;
                            }
                        }
                    }else if(result==2&&meter&&a.phase>=2){
                        /* Coalesce requests within a receive batch and during
                         * assignment reinitialization. Never emit before readback. */
                        pending|=meter;
                        printf("METER QUEUED mask=%u phase=%d\n",meter,a.phase);
                    }else if(result==2){puts("WITHHELD: measurement request");withheld++;}
                    else if(result<0)puts("REJECTED: malformed request");
                    else puts("IGNORED: unsupported message");
                    fflush(stdout);
                }
            }
            used=0;
        }
    }
    rc=announced&&replies>0&&(!assign||(a.phase==4&&!recheck_deadline))&&(!async_meter||completed>0)&&(!diagnostic||stepped)?0:1;
done:
    if(diagnostic)printf("DIAGNOSTIC complete=%d (send only, native acceptance unverified)\n",stepped);
    if(async_meter)printf("METER completed batches=%u pending=%u\n",completed,pending);
    if(assign)printf("ASSIGNMENT phase=%d (4=verified live; no automatic rollback)\n",a.phase);
    if(announced){
        (void)transmit(fd,"<discovery nts=\"ssdp:byebye\" uuid=\""ROOT"\"></discovery>");
    }
    close(fd);free(frame);
    printf("DONE announced=%d frames=%u replies=%u withheld=%u (persistent registration may remain)\n",announced,requests,replies,withheld);
    return rc;
}
static int selftest(void){
    char out[1024],wire[1024];
    const char *driver="fixture:hdrv_p1";
    const char *fmt="<%s class=\"invoke\" uuid=\"%s\" destuuid=\"%s\" serviceid=\""SVC"%s\" requestid=\"lab-1\"><u:%s xmlns:u=\""NS"%s:1\">%s</u:%s></%s>";
    struct testcase {const char *kind,*sender,*dest,*svc,*op,*body,*expect;int result;};
    const struct testcase tests[]={
        {"query",driver,PARENT,"ConnectedState","QueryStateVariable","<varName>IsConnected</varName>","<IsConnected>1</IsConnected>",1},
        {"query",driver,PARENT,"ConnectedState","QueryStateVariable","<varName>IsConnected</varName>\n<requestId>lab-1</requestId>\n<timeout>10</timeout>","<IsConnected>1</IsConnected>",1},
        {"query",driver,PARENT,"ConnectedState","QueryStateVariable","<varName>IsConnected</varName><requestId>wrong</requestId><timeout>10</timeout>",NULL,-1},
        {"query",driver,PARENT,"ConnectedState","QueryStateVariable","<varName>IsConnected</varName><requestId>lab-1</requestId><timeout>1x</timeout>",NULL,-1},
        {"action",driver,PARENT,"Configuration","SetConfigurationInt","<paramNumber>42</paramNumber><value>600</value><size>2</size><requestId>lab-1</requestId><timeout>10</timeout>","SetConfigurationIntResponse",1},
        {"action",driver,PARENT,"ManufacturerSpecific","DeviceSpecificGet","<deviceIdType>0</deviceIdType>","<deviceId>000000</deviceId>",1},
        {"action",driver,PARENT,"ManufacturerSpecific","DeviceSpecificGet","<deviceIdType>1</deviceIdType>","<deviceId>LAB-ONLY</deviceId>",1},
        {"action",driver,PARENT,"Version","VersionGet","","firmware0Version",1},
        {"action",driver,PARENT,"Configuration","SetConfigurationInt","<paramNumber>40</paramNumber><value>10</value><size>1</size>","SetConfigurationIntResponse",1},
        {"action",driver,PARENT,"Configuration","SetConfigurationInt","<paramNumber>42</paramNumber><value>600</value><size>2</size>","SetConfigurationIntResponse",1},
        {"action",driver,PARENT,"Configuration","SetConfigurationInt","<paramNumber>99</paramNumber><value>1</value><size>1</size>",NULL,0},
        {"action",driver,PARENT,"Meter","MeterGet","<scale>0</scale>",NULL,2},
        {"query",driver,EXPORT,"ElectricityFlowMeter","QueryStateVariable","<varName>CurrentElectricityFlow</varName>",NULL,2},
        {"query",driver,EXPORT,"ElectricityQuantityMeter","QueryStateVariable","<varName>CurrentElectricityQuantity</varName>",NULL,2},
        {"query","other:hdrv_p1",PARENT,"ConnectedState","QueryStateVariable","<varName>IsConnected</varName>",NULL,0},
        {"query",driver,"real-device","ConnectedState","QueryStateVariable","<varName>IsConnected</varName>",NULL,0},
        {"action",driver,PARENT,"ManufacturerSpecific","DeviceSpecificGet","<deviceIdType>0</deviceIdType><deviceIdType>1</deviceIdType>",NULL,-1},
    };
    for(size_t i=0;i<sizeof tests/sizeof tests[0];i++){
        const struct testcase *x=&tests[i];
        snprintf(wire,sizeof wire,fmt,x->kind,x->sender,x->dest,x->svc,x->op,x->svc,x->body,x->op,x->kind);
        int r=respond(wire,driver,out,sizeof out,NULL,NULL);
        if(r!=x->result||(r==1&&(!strstr(out,x->expect)||!strstr(out,"requestid=\"lab-1\"")||!strstr(out,"<requestId>lab-1</requestId>")))){
            fprintf(stderr,"selftest %zu failed (%d)\n",i,r);return 1;
        }
    }
    struct meter_sample x={0,0,0,0,0,0.0};
    const char *json="{\"schemaVersion\":1,\"sampledAt\":1000,\"result\":\"ok\",\"groupId\":123,"
        "\"deviceCount\":5,\"onlineCount\":5,\"pvPowerW\":42.500,\"rawSolarWh\":101,"
        "\"adjustedSolarWh\":11,\"status\":\"advanced\",\"resetCount\":0,\"publishedTest\":false}";
    if(parse_sample(json,"STREAM1 123 5 100 10 999 0",1001,&x)||x.wh!=10||x.watts!=42.5||
       !parse_sample(json,"STREAM1 123 5 100 10 999 0",1121,&x)){
        fprintf(stderr,"snapshot parser selftest failed\n");return 1;
    }
    puts("registration probe self-tests passed (17 frame cases + snapshot checks; no network)");
    return 0;
}
/* Independent read-only client for the native hdrv_p1 solar output.
 * Do not announce a meter or use the live probe identity on this socket. */
#define READBACK_ROOT "00000000-ec0f-4000-8000-000000000004"
static int native_readback(const char *uuid){
    if(strlen(uuid)!=36||!uuid_text(uuid)||!strncmp(uuid,"00000000-ec0f",13))return 2;
    int fd=connect_local();
    if(fd<0)return 1;
    char msg[512],chunk[2048],*frame=malloc(CAP+1);
    if(!frame){close(fd);return 1;}
    unsigned seen=0,valid=0,sent=0;
    size_t used=0,received=0;
    int64_t start=now_ms(),deadline=start+12000;
    snprintf(msg,sizeof msg,"<discovery nts=\"ssdp:connect\" uuid=\""READBACK_ROOT"\" type=\""DEV"hcb-ecoflow-readback:1\" version=\"v\" eofMarker=\"NULL\" sessionKey=\"%ld-%ld\"></discovery>",(long)getpid(),(long)time(NULL));
    if(transmit(fd,msg))goto done;
    const char *keys[]={"Flow","Quantity"};
    while(!stopped&&now_ms()<deadline&&received<LIMIT&&seen!=3){
        if(!sent&&now_ms()>=start+2000){
            for(unsigned i=0;i<2;i++){
                int n=snprintf(msg,sizeof msg,"<query class=\"invoke\" uuid=\""READBACK_ROOT"\" destuuid=\"%s\" serviceid=\""SVC"Electricity%sMeter\" requestid=\"solar-read-%u\"><u:QueryStateVariable xmlns:u=\""NS"Electricity%sMeter:1\"><varName>CurrentElectricity%s</varName><requestId>solar-read-%u</requestId><timeout>5</timeout></u:QueryStateVariable></query>",uuid,keys[i],i,keys[i],keys[i],i);
                if(n<0||(size_t)n>=sizeof msg||transmit(fd,msg))goto done;
            }
            sent=1;
        }
        struct pollfd p={fd,POLLIN,0};int n=poll(&p,1,200);
        if(n<0&&errno==EINTR)continue;
        if(n<0)break;
        if(!n)continue;
        if(!(p.revents&POLLIN))break;
        ssize_t r=recv(fd,chunk,sizeof chunk,0);
        if(r<0&&(errno==EAGAIN||errno==EINTR))continue;
        if(r<=0)break;
        for(ssize_t i=0;i<r;i++){
            received++;
            if(chunk[i]){if(used==CAP)goto done;frame[used++]=chunk[i];continue;}
            frame[used]=0;used=0;
            const char *q=space(frame),*e=strchr(q,'>');
            if(!sent||!e||strncmp(q,"<query ",7))continue;
            char sender[64],dest[64],cls[24],svc[128],id[128];
            if(attr(q+7,e,"uuid",sender,sizeof sender)!=1||strcmp(sender,uuid)||
               attr(q+7,e,"destuuid",dest,sizeof dest)!=1||strcmp(dest,READBACK_ROOT)||
               attr(q+7,e,"class",cls,sizeof cls)!=1||strcmp(cls,"response")||
               attr(q+7,e,"serviceid",svc,sizeof svc)!=1||
               attr(q+7,e,"requestid",id,sizeof id)!=1)continue;
            for(unsigned j=0;j<2;j++){
                char service[128],request[32],tag[64],close_tag[64];
                snprintf(service,sizeof service,SVC"Electricity%sMeter",keys[j]);
                snprintf(request,sizeof request,"solar-read-%u",j);
                if(strcmp(svc,service)||strcmp(id,request)||(seen&(1u<<j)))continue;
                snprintf(tag,sizeof tag,"<CurrentElectricity%s>",keys[j]);
                snprintf(close_tag,sizeof close_tag,"</CurrentElectricity%s>",keys[j]);
                const char *value=strstr(e+1,tag);
                seen|=1u<<j;
                printf("NATIVE RX %s\n",q);
                if(value){
                    value+=strlen(tag);char *end=NULL;errno=0;
                    double v=strtod(value,&end);
                    if(!errno&&end!=value&&v>=0&&v<=2147483647.0&&!strncmp(end,close_tag,strlen(close_tag))){
                        valid|=1u<<j;
                        printf("NATIVE %s: %.3f %s\n",keys[j],v,j?"Wh":"W");
                    }
                }
                if(!(valid&(1u<<j)))printf("NATIVE %s: response without usable value\n",keys[j]);
                fflush(stdout);
            }
        }
    }
done:
    if(!(seen&1))puts("NATIVE Flow: no correlated response");
    if(!(seen&2))puts("NATIVE Quantity: no correlated response");
    close(fd);free(frame);
    return valid==3?0:1;
}
int main(int argc,char **argv){
    if(argc==3&&!strcmp(argv[1],"--read-native-solar")){
        signal(SIGINT,halt);signal(SIGTERM,halt);signal(SIGPIPE,SIG_IGN);
        return native_readback(argv[2]);
    }
    if(argc==2&&!strcmp(argv[1],"--self-test"))return selftest();
    if(argc==2&&!strcmp(argv[1],"--check-snapshot")){
        struct meter_sample sample={0,0,0,0,0,0.0};
        if(!unassigned()||load_sample(&sample))return 1;
        printf("Fresh sample: %.3f W, durable %"PRId64" Wh (no network)\n",sample.watts,sample.wh);
        return 0;
    }
    int diagnostic=argc>1&&!strcmp(argv[1],"--live-synthetic-meter");
    int64_t diagnostic_base=-1;
    if(diagnostic&&argc==6&&!strcmp(argv[4],"--ack-native-baseline-wh")){
        const char *b=argv[5];
        if(!number(&b,WH_LIMIT-1,&diagnostic_base)||*b)return 2;
    }
    if((diagnostic?(argc!=6||diagnostic_base<0):(argc!=4||
       (strcmp(argv[1],"--live-registration")&&strcmp(argv[1],"--live-measurements")&&strcmp(argv[1],"--live-solar-assignment")&&strcmp(argv[1],"--live-meter-get"))))||strcmp(argv[2],"--ack-persistent-device")){
        fprintf(stderr,"Usage: %s --self-test | --check-snapshot | --read-native-solar UUID | --live-registration/--live-measurements/--live-solar-assignment/--live-meter-get --ack-persistent-device SECONDS (10-120)\n"
          "       %s --live-synthetic-meter --ack-persistent-device SECONDS (30-120) --ack-native-baseline-wh WH\n",argv[0],argv[0]);return 2;
    }
    char *end;long seconds=strtol(argv[3],&end,10);
    if(!*argv[3]||*end||seconds<(diagnostic?30:10)||seconds>120)return 2;
    signal(SIGINT,halt);signal(SIGTERM,halt);signal(SIGPIPE,SIG_IGN);
    int async_meter=diagnostic||!strcmp(argv[1],"--live-meter-get");
    return live((unsigned)seconds,strcmp(argv[1],"--live-registration")!=0,
                async_meter||!strcmp(argv[1],"--live-solar-assignment"),async_meter,diagnostic_base);
}
