#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "digital.h"
#include "cgi-json.h"

#ifndef E200_WEB_HOST
#define E200_WEB_HOST "192.168.3.122:8080"
#endif

static const char *env(const char *key)
{
    const char *v=getenv(key);
    return v?v:"";
}

static int reject(const char *status,const char *reason)
{
    char json[64];
    snprintf(json,sizeof(json),"{\"state\":\"%s\"}",reason);
    return cgi_json(status,json);
}

static int length(const char *s)
{
    int n=0;
    if(!*s) return 0;
    for(;*s>='0' && *s<='9';++s) {
        n=n*10+*s-'0';
        if(n>127) return 0;
    }
    return *s?0:n;
}

static int parse(const char *s,double out[4])
{
    for(unsigned i=0;i<4;++i) {
        const char *p=s;
        while((*p>='0' && *p<='9') || (*p && strchr(".+-eE",*p))) ++p;
        if(p==s || *p!=(i<3?',':'\0')) return 0;
        char *end;
        out[i]=strtod(s,&end);
        if(end!=p || !isfinite(out[i])) return 0;
        if(i<3) s=p+1;
    }
    return fabs(out[0])<=90 && fabs(out[1])<=180 && out[2]>=-500 && out[2]<=100000 &&
        out[3]>=1 && out[3]<=60 && floor(out[3])==out[3];
}

static int run_id(char id[17])
{
    unsigned char nonce[8];
    FILE *f=fopen("/dev/urandom","rb");
    if(!f) return 0;
    size_t n=fread(nonce,1,sizeof(nonce),f);
    fclose(f);
    if(n!=sizeof(nonce)) return 0;
    for(size_t i=0;i<n;++i) snprintf(id+2*i,3,"%02x",nonce[i]);
    return 1;
}

int main(void)
{
    if(strcmp(env("SCRIPT_NAME"),"/cgi-bin/digital") || *env("PATH_INFO") || *env("QUERY_STRING"))
        return reject("404 Not Found","invalid_endpoint");
    if(strcmp(env("HTTP_HOST"),E200_WEB_HOST)) return reject("403 Forbidden","forbidden");
    if(!strcmp(env("REQUEST_METHOD"),"GET")) {
        return cgi_json("200 OK",web_digital_profile()?"{\"state\":\"ready\"}":"{\"state\":\"unsupported\"}");
    }
    if(strcmp(env("REQUEST_METHOD"),"POST")) return reject("405 Method Not Allowed","invalid_method");
    if(strcmp(env("HTTP_ORIGIN"),"http://" E200_WEB_HOST)) return reject("403 Forbidden","forbidden");
    if(strcmp(env("CONTENT_TYPE"),"application/vnd.e200.scene"))
        return reject("415 Unsupported Media Type","invalid_content_type");
    char body[128],id[17];
    const int n=length(env("CONTENT_LENGTH"));
    double fields[4];
    if(!n) return reject("400 Bad Request","invalid_scene");
    alarm(3);
    size_t got=fread(body,1,(size_t)n,stdin);
    alarm(0);
    if(got!=(size_t)n || memchr(body,0,got)) return reject("400 Bad Request","invalid_scene");
    body[n]=0;
    if(!parse(body,fields)) return reject("400 Bad Request","invalid_scene");
    if(!web_digital_profile()) return reject("409 Conflict","unsupported");
    if(!run_id(id)) return reject("503 Service Unavailable","unavailable");
    struct web_result r={.terminal=-1};
    const unsigned seconds=(unsigned)fields[3];
    int rc=web_digital_run(fields[0],fields[1],fields[2],seconds,&r);
    if(rc==4) return reject("409 Conflict","unsupported");
    int ok=!rc && r.armed && r.frames==10*seconds && r.samples==UINT64_C(7680000)*seconds &&
        r.saw_iq && !r.clipped && r.counters_valid && r.terminal==2 && r.cleanup==1;
    static const char *const states[]={"idle","running","done","fault"};
    char json[768];
    int size=snprintf(json,sizeof(json),"{\"state\":\"%s\",\"reason\":\"%s\",\"run_id\":\"%s\",\"armed\":%s,"
           "\"fpga_state\":\"%s\",\"cleanup\":\"%s\",\"counters_valid\":%s,"
           "\"frames\":%" PRIu32 ",\"expected_frames\":%u,\"samples\":%" PRIu64 ",\"expected_samples\":%" PRIu64
           ",\"clipped\":%" PRIu32 ",\"nonzero_iq\":%s,"
           "\"lat\":%.17g,\"lon\":%.17g,\"height_m\":%.17g,\"duration_s\":%u}",
           ok?"done":rc==2?"invalid_scene":rc==3?"busy_or_unavailable":"failed",
           ok?"none":r.reason?r.reason:"evidence_mismatch",id,r.armed?"true":"false",
           r.terminal>=0 && r.terminal<4?states[r.terminal]:"unknown",
           r.cleanup==1?"idle":r.cleanup<0?"unconfirmed":"not_started",r.counters_valid?"true":"false",
           r.frames,10*seconds,r.samples,UINT64_C(7680000)*seconds,r.clipped,r.saw_iq?"true":"false",
           fields[0],fields[1],fields[2],seconds);
    if(size<0 || (size_t)size>=sizeof(json)) return reject("503 Service Unavailable","unavailable");
    return cgi_json(ok?"200 OK":"409 Conflict",json);
}
