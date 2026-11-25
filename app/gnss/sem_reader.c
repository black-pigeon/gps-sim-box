/* SPDX-License-Identifier: MIT
 * SEM record-reading structure adapted from multi-sdr-gps-sim/almanac.c,
 * Copyright (c) 2026 Mictronics; full license in reference/multi-sdr-gps-sim-core/LICENSE.
 * Strict, reentrant file-only adaptation: no downloads, clamping or partial success. */
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "navigation_internal.h"
typedef struct { FILE *file;size_t line;char text[256]; } reader;
static int line(reader *r)
{
    size_t n=0;int c;
    while((c=fgetc(r->file))!=EOF && c!='\n') {
        if(n>=sizeof(r->text)-1 || c==0 || (c<32 && c!='\r' && c!='\t') || c>126) return -1;
        r->text[n++]=(char)c;
    }
    if(ferror(r->file)) return -1;
    if(c==EOF && !n) return 0;
    /* Accept CRLF, but never treat an embedded CR as a second terminator. */
    if(c=='\n' && n && r->text[n-1]=='\r') --n;
    for(size_t i=0;i<n;++i) if(r->text[i]=='\r') return -1;
    ++r->line;r->text[n]=0;return 1;
}
static int blank(const char *s)
{
    for(;*s;++s) if(!isspace((unsigned char)*s)) return 0;
    return 1;
}
static int number(const char **cursor,double *out)
{
    const char *p=*cursor;while(isspace((unsigned char)*p)) ++p;
    char token[80];size_t n=0;
    while(*p && !isspace((unsigned char)*p)) {
        if(n>=sizeof(token)-1) return 0;
        token[n++]=*p++;
    }
    token[n]=0;
    size_t i=0,digits=0;
    if(token[i]=='+' || token[i]=='-') ++i;
    while(isdigit((unsigned char)token[i])) {++i;++digits;}
    if(token[i]=='.') {++i;while(isdigit((unsigned char)token[i])) {++i;++digits;}}
    if(!digits) return 0;
    if(token[i]=='e' || token[i]=='E' || token[i]=='D' || token[i]=='d') {
        token[i++]='E';if(token[i]=='+' || token[i]=='-') ++i;
        size_t first=i;while(isdigit((unsigned char)token[i])) ++i;
        if(i==first) return 0;
    }
    if(token[i]) return 0;
    errno=0;char *end;double value=strtod(token,&end);
    if(errno || *end || !isfinite(value)) return 0;
    *cursor=p;*out=value;return 1;
}
static int numbers(const char *p,double *out,int n)
{
    for(int i=0;i<n;++i) if(!number(&p,&out[i])) return 0;
    return blank(p);
}
static int integer_line(reader *r,unsigned lo,unsigned hi,unsigned *out,int optional)
{
    if(line(r)!=1) return 0;
    if(optional && blank(r->text)) {*out=0;return 1;}
    double value;
    if(!numbers(r->text,&value,1) || value<lo || value>hi || value!=floor(value)) return 0;
    *out=(unsigned)value;return 1;
}
static int parse(reader *r,const gnss_sem_options *o,gnss_almanac_set *s,gnss_error *e)
{
    if(line(r)!=1) return gnss_fail(e,GNSS_E_FORMAT,r->line,"Missing SEM header");
    const char *p=r->text;double count;
    if(!number(&p,&count) || count<1 || count>32 || count!=floor(count))
        return gnss_fail(e,GNSS_E_FORMAT,r->line,"Invalid SEM record count");
    while(isspace((unsigned char)*p)) ++p;
    size_t title=strlen(p);
    if(!title || title>24) return gnss_fail(e,GNSS_E_FORMAT,r->line,"Missing/long SEM title");
    double epoch[2];
    if(line(r)!=1 || !numbers(r->text,epoch,2) || epoch[0]<0 || epoch[0]>1000000 || epoch[0]!=floor(epoch[0]))
        return gnss_fail(e,GNSS_E_FORMAT,r->line,"Invalid SEM epoch record");
    s->raw_week=(uint32_t)epoch[0];s->week_modulus=o->week_modulus;
    int32_t week=(int32_t)s->raw_week;
    if(o->week_modulus) {
        if(s->raw_week>=o->week_modulus) return gnss_fail(e,GNSS_E_WEEK,r->line,"SEM week not a residue in chosen modulus");
        int32_t diff=week-o->scenario.week,mod=(int32_t)o->week_modulus;
        diff%=mod;if(diff<0) diff+=mod;
        if(diff==mod/2) return gnss_fail(e,GNSS_E_WEEK,r->line,"Ambiguous SEM week era");
        if(diff>mod/2) diff-=mod;
        week=o->scenario.week+diff;
    }
    s->epoch=(gnss_gps_time){week,epoch[1]};
    if(!gnss_time_valid(s->epoch) || epoch[1]>602112 || fmod(epoch[1],4096)!=0)
        return gnss_fail(e,GNSS_E_RANGE,r->line,"Invalid SEM full week/toa");
    if(fabs(gnss_time_delta(s->epoch,o->scenario))>o->max_age_s)
        return gnss_fail(e,GNSS_E_STALE,r->line,"SEM reference time outside caller age policy");
    for(unsigned k=0;k<(unsigned)count;++k) {
        int status;do {status=line(r);} while(status==1 && blank(r->text));
        double id;
        if(status!=1 || !numbers(r->text,&id,1) || id<1 || id>32 || id!=floor(id) || s->sv[(unsigned)id-1].present)
            return gnss_fail(e,GNSS_E_FORMAT,r->line,"Missing/duplicate/invalid SEM PRN");
        gnss_almanac *a=&s->sv[(unsigned)id-1];unsigned svn,ura,h,config;
        if(!integer_line(r,0,255,&svn,1) || !integer_line(r,0,15,&ura,0))
            return gnss_fail(e,GNSS_E_FORMAT,r->line,"Invalid SEM SVN/URA");
        double x[9];
        for(int j=0;j<3;++j)
            if(line(r)!=1 || !numbers(r->text,x+3*j,3))
                return gnss_fail(e,GNSS_E_FORMAT,r->line,"Missing/invalid SEM numeric triplet");
        if(!integer_line(r,0,63,&h,0) || !integer_line(r,0,15,&config,0) || (config&7)>5)
            return gnss_fail(e,GNSS_E_FORMAT,r->line,"Invalid SEM health/configuration");
        *a=(gnss_almanac){.present=1,.svid=(uint8_t)id,.svn=(uint16_t)svn,.ura_index=(uint8_t)ura,
            .health6=(uint8_t)h,.health8=(uint8_t)(h<32?h:224+(h&31)),
            .config=(uint8_t)(config&7),.as_flag=(uint8_t)(config>>3),
            .ecc=x[0],.delta_i=x[1]*GNSS_PI,.omgdot=x[2]*GNSS_PI,
            .sqrta=x[3],.omg0=x[4]*GNSS_PI,.aop=x[5]*GNSS_PI,.m0=x[6]*GNSS_PI,.af0=x[7],.af1=x[8]};
        ++s->count;
    }
    int status;do {status=line(r);} while(status==1 && blank(r->text));
    if(status!=0) return gnss_fail(e,GNSS_E_FORMAT,r->line,"Extra/malformed SEM trailing data");
    gnss_almanac_set ignored;return gnss_validate_set(s,&ignored,e);
}
int gnss_sem_read(const char *path,const gnss_sem_options *options,gnss_almanac_set *out,gnss_error *e)
{
    if(!path || !options || !out || !gnss_time_valid(options->scenario)
       || !isfinite(options->max_age_s) || options->max_age_s<=0 || options->max_age_s>28*86400.
       || (options->week_modulus!=0 && options->week_modulus!=256 && options->week_modulus!=1024)
       || options->health_policy!=GNSS_SEM_ALL_DATA_BAD)
        return gnss_fail(e,GNSS_E_ARGUMENT,0,"Invalid SEM path/output/options");
    FILE *f=fopen(path,"rb");if(!f) return gnss_fail(e,GNSS_E_IO,0,"Cannot open SEM file");
    reader r={.file=f};gnss_almanac_set s={0};int rc=parse(&r,options,&s,e);
    if(fclose(f) && !rc) rc=gnss_fail(e,GNSS_E_IO,r.line,"SEM close failed");
    if(rc) return rc;
    *out=s;return gnss_fail(e,0,0,"");
}
