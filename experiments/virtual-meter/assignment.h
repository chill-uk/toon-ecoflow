/* SPDX-License-Identifier: MIT
 * Narrow, opt-in trial for a single physical P1 electricity/gas adapter.
 * No disk writes. Never reassign a real device or overwrite logger bindings.
 */
#define P1_MASK 18
#define SOLAR_MASK 64
struct assignment {
    char physical[37];
    unsigned queries;
    int phase; /* 0=initializing, 1=read before, 2=set, 3=read after, 4=verified */
};
static int uuid_text(const char *p){
    for(int i=0;i<36;i++){
        if(i==8||i==13||i==18||i==23){if(p[i]!='-')return 0;}
        else if(!isxdigit((unsigned char)p[i]))return 0;
    }
    return 1;
}
/* Captured disk format: dependency and measureTypes occur in the same
 * <device> element. Require exactly one existing non-lab assignment (18).
 * Allow a lab connection with no assigned sensors or exactly solar (64)
 * only after issuing the explicitly authorised assignment. */
static int assignment_disk(struct assignment *a,int initial){
    if(!legacy_off())return 0;
    char *buf=malloc(131072);
    if(!buf)return 0;
    int ok=0,physical=0,lab=0;
    if(read_small(P1_PATH,buf,131072))goto done;
    if(initial&&strstr(buf,"00000000-ec0f"))goto done;
    const char *p=buf;
    while((p=strstr(p,"<measureTypes>"))){
        const char *d=buf,*prev=NULL;
        while((d=strstr(d,"<device>"))&&d<p){prev=d;d+=8;}
        if(!prev)goto done;
        const char *close=strstr(prev,"</device>");
        const char *dep=strstr(prev,"<dependency>");
        if(!close||close<p||!dep||dep>p)goto done;
        dep+=12;
        const char *end=strstr(dep,"</dependency>");
        if(!end||end-dep!=36||!uuid_text(dep))goto done;
        char id[37];memcpy(id,dep,36);id[36]=0;
        p+=14;
        int64_t mask;
        if(!number(&p,65535,&mask)||strncmp(p,"</measureTypes>",15))goto done;
        if(!strcmp(id,PARENT)){
            if(++lab!=1||initial||!(mask==0||(a->phase>=2&&mask==SOLAR_MASK)))goto done;
        }else{
            if(++physical!=1||mask!=P1_MASK||!strncmp(id,"00000000-ec0f",13))goto done;
            if(initial)memcpy(a->physical,id,sizeof id);
            else if(strcmp(id,a->physical))goto done;
        }
    }
    ok=physical==1;
done:
    free(buf);
    if(!ok)fprintf(stderr,"Assignment guard: unexpected persisted P1 measurement configuration\n");
    return ok;
}
static int control_send(int fd,const char *driver,const char *operation,const char *body){
    char msg[1024];
    int n=snprintf(msg,sizeof msg,
        "<action class=\"invoke\" uuid=\""ROOT"\" destuuid=\"%s\" serviceid=\""SVC"default\">"
        "<u:%s xmlns:u=\""NS"default:1\">%s</u:%s></action>",driver,operation,body,operation);
    if(n<0||(size_t)n>=sizeof msg)return -1;
    printf("CONTROL TX %s\n",msg);fflush(stdout);
    return transmit(fd,msg);
}
/* Match only the exact known response envelope from the physical driver.
 * The body is a strict, compact form of the captured sensor configuration. */
static int control_body(const char *xml,const char *driver,char *body,size_t cap){
    const char *p=space(xml);
    if(strncmp(p,"<action ",8))return 0;
    p+=8;
    const char *e=strchr(p,'>');
    if(!e)return 0;
    char sender[128],dest[64],cls[24],svc[128];
    if(attr(p,e,"uuid",sender,sizeof sender)!=1||strcmp(sender,driver)||
       attr(p,e,"destuuid",dest,sizeof dest)!=1||strcmp(dest,ROOT)||
       attr(p,e,"class",cls,sizeof cls)!=1||strcmp(cls,"response")||
       attr(p,e,"serviceid",svc,sizeof svc)!=1||strcmp(svc,SVC"default"))return 0;
    size_t i=0;
    for(p=e+1;*p;p++){
        if(isspace((unsigned char)*p))continue;
        if(i+1>=cap)return -1;
        body[i++]=*p;
    }
    body[i]=0;return 1;
}
static int sensor_block(char *out,size_t cap,const char *id,const char *sensors){
    int n=snprintf(out,cap,"<device><sensors>%s</sensors><deviceUuid>%s</deviceUuid></device>",sensors,id);
    return n>=0&&(size_t)n<cap;
}
static int config_matches(const char *body,const struct assignment *a,int after){
    const char *prefix="<u:GetSensorConfigurationResponsexmlns:u=\""NS"default:1\">";
    const char *suffix="</u:GetSensorConfigurationResponse></action>";
    const char *orders[]={"<sensor>p1Elec</sensor><sensor>p1Gas</sensor>",
                          "<sensor>p1Gas</sensor><sensor>p1Elec</sensor>"};
    char p1[256],lab[256],expected[1024];
    if(!sensor_block(lab,sizeof lab,PARENT,"<sensor>analogSolar</sensor>"))return 0;
    for(unsigned i=0;i<2;i++){
        if(!sensor_block(p1,sizeof p1,a->physical,orders[i]))return 0;
        snprintf(expected,sizeof expected,"%s%s%s%s",prefix,p1,after?lab:"",suffix);
        if(!strcmp(body,expected))return 1;
        if(after){
            snprintf(expected,sizeof expected,"%s%s%s%s",prefix,lab,p1,suffix);
            if(!strcmp(body,expected))return 1;
        }
    }
    return 0;
}
static int assignment_step(int fd,const char *xml,const char *driver,struct assignment *a){
    char body[4096];
    int r=control_body(xml,driver,body,sizeof body);
    if(r<=0)return r;
    printf("CONTROL RX %s\n",xml);fflush(stdout);
    if(a->phase==1){
        if(!config_matches(body,a,0)||!assignment_disk(a,0))return -1;
        a->phase=2;
        return control_send(fd,driver,"SetSensorConfiguration",
          "<devices><device><deviceUuid>"PARENT"</deviceUuid>"
          "<sensors><sensor>analogSolar</sensor></sensors></device></devices>")?-1:1;
    }
    if(a->phase==2){
        if(strcmp(body,"<u:SetSensorConfigurationResponsexmlns:u=\""NS"default:1\">"
                       "<success>true</success></u:SetSensorConfigurationResponse></action>"))return -1;
        a->phase=3;
        return control_send(fd,driver,"GetSensorConfiguration","")?-1:1;
    }
    if(a->phase==3){
        if(!config_matches(body,a,1)||!assignment_disk(a,0))return -1;
        a->phase=4;puts("VERIFIED: live analogSolar assignment; physical P1 electricity/gas preserved");
        fflush(stdout);return 1;
    }
    return 0;
}
