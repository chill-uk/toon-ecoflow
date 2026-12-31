#define main daemon_main
#include "../toon-ecoflow.c"
#undef main
#include <assert.h>
int main(void){
    struct capacity_check cap={0,0};
    assert(!capacity_accept(&cap,16528));
    assert(capacity_accept(&cap,16528));
    assert(!capacity_accept(&cap,8848));
    assert(capacity_accept(&cap,16528));
    assert(!capacity_accept(&cap,8848));
    assert(capacity_accept(&cap,8848));
    assert(cap.confirmed==8848);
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
    /* Local midnight on a GMT shell, including 23/25-hour DST days. */
    assert(daily_timezone("Europe/Amsterdam")==0);
    int64_t start=0,end=0;
    assert(day_bounds(1798701624,&start,&end)==0);
    assert(end-start==86400&&start%86400==82800);
    assert(day_bounds(1774785600,&start,&end)==0&&end-start==82800);
    assert(day_bounds(1792929600,&start,&end)==0&&end-start==90000);
    assert(daily_timezone("../bad")<0);
    assert(daily_timezone("UTC")==0);
    assert(day_bounds(1798701624,&start,&end)==0&&start%86400==0);
    struct daily day={0};
    struct counter previous=c;
    c.updated=start+3600;
    assert(daily_next(&day,&previous,&c,start,c.updated)==1&&day.partial&&day.base==46);
    c.total+=12;
    assert(daily_next(&day,&previous,&c,start,c.updated)==0&&c.total-day.base==12);
    char dp[]="/tmp/toon-ecoflow-day.XXXXXX";fd=mkstemp(dp);assert(fd>=0);close(fd);
    assert(daily_save(dp,&day)==0);
    struct daily day2={0};assert(daily_load(dp,&day2)==0);
    assert(day2.base==46&&day2.partial&&day2.start==start);
    assert(daily_next(&day2,&previous,&c,start-86400,c.updated)==-1);
    previous=c;previous.updated=end-60;c.updated=end+60;
    assert(daily_next(&day2,&previous,&c,end,c.updated)==1&&!day2.partial&&day2.base==58);
    previous=c;previous.updated=end+86400-60;c.updated=end+86400+60;c.total+=20;
    assert(daily_next(&day2,&previous,&c,end+86400,c.updated)==1&&day2.partial);
    c.resets++;assert(daily_next(&day2,&previous,&c,end+86400,c.updated)==0&&day2.resets!=c.resets);
    c.group++;assert(daily_next(&day2,&previous,&c,end+86400,c.updated)==-1);
    unlink(dp);
    /* Verify both isolated device descriptions and NUL-framed notifications.
     * Socketpair avoids ever connecting to a real Toon hub. */
    int peer[2];assert(socketpair(AF_UNIX,SOCK_STREAM,0,peer)==0);
    assert(fcntl(peer[0],F_SETFL,O_NONBLOCK)==0);
    assert(bxt_publish(&peer[0],46,128.6,0)==0);
    assert(shutdown(peer[0],SHUT_WR)==0);
    char frames[4096];size_t used=0;ssize_t n;
    while((n=read(peer[1],frames+used,sizeof frames-used))>0)used+=(size_t)n;
    assert(n==0&&used>0&&used<sizeof frames&&frames[used-1]==0);
    char *f=frames;
    assert(strstr(f,DEV)&&strstr(f,POWER_DEV)&&strstr(f,"ElectricityFlowMeter"));
    f+=strlen(f)+1;
    assert(strstr(f,DEV)&&strstr(f,"<CurrentElectricityQuantity>46</CurrentElectricityQuantity>"));
    f+=strlen(f)+1;
    assert(strstr(f,POWER_DEV)&&strstr(f,"<CurrentElectricityFlow>129</CurrentElectricityFlow>"));
    f+=strlen(f)+1;assert(f==frames+used);
    close(peer[0]);close(peer[1]);
    /* Fail closed if old Solar Panel is installed but unconfigured/enabled. */
    char legacy[]="/tmp/ecoflow-legacy.XXXXXX";fd=mkstemp(legacy);assert(fd>=0);close(fd);
    assert(!legacy_disabled(legacy,legacy));
    FILE *setting=fopen(legacy,"w");assert(setting);
    fputs("{\"enablePolling\":\"Yes\"}",setting);fclose(setting);
    assert(!legacy_disabled(legacy,legacy));
    setting=fopen(legacy,"w");assert(setting);
    fputs("{\"enablePolling\" : \"No\"}",setting);fclose(setting);
    assert(legacy_disabled(legacy,legacy));
    setting=fopen(legacy,"w");assert(setting);
    fputs("{\"enablePolling\":\"No\",\"enablePolling\":\"Yes\"}",setting);fclose(setting);
    assert(!legacy_disabled(legacy,legacy));
    unlink(legacy);assert(legacy_disabled(legacy,legacy));
    /* Dedicated identities, offset arithmetic, and no native binding action. */
    int64_t native_total=0;
    assert(native_quantity(46,1000,&native_total)==0&&native_total==1046);
    assert(native_quantity(46,-45,&native_total)==0&&native_total==1);
    assert(native_quantity(46,-47,&native_total)<0);
    assert(native_quantity(MAX_WH,1,&native_total)<0);
    assert(socketpair(AF_UNIX,SOCK_STREAM,0,peer)==0);
    assert(fcntl(peer[0],F_SETFL,O_NONBLOCK)==0);
    assert(bxt_publish(&peer[0],1046,128.6,1)==0);
    assert(shutdown(peer[0],SHUT_WR)==0);
    used=0;while((n=read(peer[1],frames+used,sizeof frames-used))>0)used+=(size_t)n;
    assert(n==0&&used>0&&used<sizeof frames&&frames[used-1]==0);
    f=frames;
    assert(strstr(f,NATIVE_ROOT)&&strstr(f,NATIVE_QUANTITY)&&strstr(f,NATIVE_POWER));
    assert(!strstr(f,ROOT)&&!strstr(f,DEV)&&!strstr(f,"hdrv_p1")&&!strstr(f,"SetRrdDeviceUuid"));
    f+=strlen(f)+1;assert(strstr(f,NATIVE_QUANTITY)&&strstr(f,">1046<"));
    f+=strlen(f)+1;assert(strstr(f,NATIVE_POWER)&&strstr(f,">129<"));
    f+=strlen(f)+1;assert(f==frames+used);
    close(peer[0]);close(peer[1]);
    /* Read-only audit: only complete NUL-framed P1 discoveries are printed.
     * Other notifications and an unterminated discovery must be ignored. */
    assert(socketpair(AF_UNIX,SOCK_STREAM,0,peer)==0);
    const char discovery[]="BoxTalk Hub Ready.\n<discovery nts=\"ssdp:alive\" type=\"hdrv_p1\"><device intAddr=\"solar\"/></discovery>";
    const char unrelated[]="<discovery type=\"other\"></discovery>";
    const char notice[]="<notify uuid=\"hdrv_p1\">ignore</notify>";
    assert(write(peer[1],unrelated,sizeof unrelated)==(ssize_t)sizeof unrelated);
    assert(write(peer[1],notice,sizeof notice)==(ssize_t)sizeof notice);
    assert(write(peer[1],discovery,33)==33);
    assert(write(peer[1],discovery+33,sizeof discovery-33)==(ssize_t)(sizeof discovery-33));
    assert(write(peer[1],discovery,sizeof discovery-1)==(ssize_t)(sizeof discovery-1));
    assert(shutdown(peer[1],SHUT_WR)==0);
    FILE *capture=tmpfile();assert(capture);
    assert(probe_read(peer[0],capture,mono()+1000)==0);
    rewind(capture);
    char line[256];assert(fgets(line,sizeof line,capture));
    assert(!strncmp(line,"<discovery",10)&&strstr(line,"solar")&&strstr(line,"hdrv_p1"));
    assert(!fgets(line,sizeof line,capture));
    fclose(capture);
    /* The reader did not transmit any notification, subscription or query. */
    assert(fcntl(peer[1],F_SETFL,O_NONBLOCK)==0);
    assert(recv(peer[1],line,sizeof line,0)<0&&(errno==EAGAIN||errno==EWOULDBLOCK));
    close(peer[0]);close(peer[1]);
    assert(socketpair(AF_UNIX,SOCK_STREAM,0,peer)==0);
    assert(write(peer[1],unrelated,sizeof unrelated)==(ssize_t)sizeof unrelated);
    assert(shutdown(peer[1],SHUT_WR)==0);
    capture=tmpfile();assert(capture);
    assert(probe_read(peer[0],capture,mono()+1000)==1);
    rewind(capture);assert(!fgets(line,sizeof line,capture));
    fclose(capture);close(peer[0]);close(peer[1]);
    puts("counter and BoxTalk frame tests passed");return 0;
}
