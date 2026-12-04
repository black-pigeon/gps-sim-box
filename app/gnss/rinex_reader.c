#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gnss_orbit.h"
#include "navigation_internal.h"
typedef struct { FILE *file;size_t number;char text[256]; } reader;
static int read_line(reader *r)
{
    int c;size_t n=0;++r->number;
    while((c=fgetc(r->file))!=EOF && c!='\n') {
        if(n>=sizeof(r->text)-1 || c==0 || c>126 || (c<32 && c!='\r' && c!='\t')) return -1;
        r->text[n++]=(char)c;
    }
    if(ferror(r->file)) return -1;
    if(c==EOF && !n) return 0;
    if(c=='\n' && n && r->text[n-1]=='\r') --n;
    for(size_t k=0;k<n;++k) if(r->text[k]=='\r') return -1;
    r->text[n]=0;return 1;
}
static int blank(const char *p) {for(;*p;++p) if(!isspace((unsigned char)*p)) return 0;return 1;}
static int number(const char *s,double *out)
{
    char token[80];size_t n=0;
    while(isspace((unsigned char)*s)) ++s;
    while(*s && !isspace((unsigned char)*s)) {if(n==sizeof(token)-1) return 0;token[n++]=*s++;}
    if(!blank(s) || !n) return 0;
    token[n]=0;size_t k=0,digits=0;
    if(token[k]=='+' || token[k]=='-') ++k;
    while(isdigit((unsigned char)token[k])) {++k;++digits;}
    if(token[k]=='.') {++k;while(isdigit((unsigned char)token[k])) {++k;++digits;}}
    if(!digits) return 0;
    if(token[k]=='e' || token[k]=='E' || token[k]=='d' || token[k]=='D') {
        token[k++]='E';if(token[k]=='+' || token[k]=='-') ++k;
        size_t first=k;while(isdigit((unsigned char)token[k])) ++k;
        if(k==first) return 0;
    }
    if(token[k]) return 0;
    errno=0;char *end;double x=strtod(token,&end);
    if(errno || *end || !isfinite(x)) return 0;
    *out=x;return 1;
}
static int field(const char *line,size_t first,size_t width,int optional,double *out)
{
    char text[80];size_t len=strlen(line);
    if(width>=sizeof(text)) return 0;
    for(size_t k=0;k<width;++k) text[k]=first+k<len?line[first+k]:' ';
    text[width]=0;
    if(optional && blank(text)) {*out=NAN;return 1;}
    return number(text,out);
}
static int integer(double x,int lo,int hi) {return isfinite(x) && x>=lo && x<=hi && floor(x)==x;}
static long days(int y,int m,int d)
{
    y-=m<=2;int era=(y>=0?y:y-399)/400;unsigned yoe=(unsigned)(y-era*400);
    unsigned doy=(153*(unsigned)(m+(m>2?-3:9))+2)/5+(unsigned)d-1;
    return era*146097L+(long)(yoe*365+yoe/4-yoe/100+doy)-719468;
}
static int calendar(const char *line,int *svid,gnss_gps_time *time)
{
    double a[7];const char *p=line;
    for(int k=0;k<7;++k) {
        while(p<line+22 && isspace((unsigned char)*p)) ++p;
        const char *first=p;while(p<line+22 && !isspace((unsigned char)*p)) ++p;
        char token[24];size_t n=(size_t)(p-first);if(!n || n>=sizeof(token)) return 0;
        memcpy(token,first,n);token[n]=0;if(!number(token,a+k)) return 0;
    }
    while(p<line+22) if(!isspace((unsigned char)*p++)) return 0;
    if(!integer(a[0],1,32) || !integer(a[1],0,99) || !integer(a[2],1,12) || !integer(a[3],1,31)
       || !integer(a[4],0,23) || !integer(a[5],0,59) || a[6]<0 || a[6]>=60) return 0;
    int y=(int)a[1]+(a[1]<80?2000:1900),m=(int)a[2],d=(int)a[3];
    static const int count[]={31,28,31,30,31,30,31,31,30,31,30,31};
    int leap=y%4==0 && (y%100!=0 || y%400==0);
    if(d>count[m-1]+(m==2?leap:0)) return 0;
    double total=(days(y,m,d)-days(1980,1,6))*86400.+a[4]*3600+a[5]*60+round(a[6]*1e5)/1e5;
    double week=floor(total/604800.);if(week<0 || week>1000000) return 0;
    *svid=(int)a[0];*time=(gnss_gps_time){(int32_t)week,total-week*604800.};return 1;
}
static int header(reader *r,gnss_rinex_header *h)
{
    if(read_line(r)!=1 || strlen(r->text)<61 || !field(r->text,0,9,0,&h->version)
       || h->version<2 || h->version>=3 || r->text[20]!='N') return 0;
    /* RINEX2 GPS navigation uses file type N in column 21. Other GNSS
     * navigation types use different codes; reserved columns stay blank. */
    char type[21];memcpy(type,r->text+20,20);type[20]=0;
    size_t type_length=strlen(type);
    while(type_length && type[type_length-1]==' ') type[--type_length]=0;
    if((strcmp(type,"NAVIGATION DATA") && strcmp(type,"N: GPS NAV DATA") && strcmp(type,"N"))
       || strspn(r->text+40," ")<20) return 0;
    for(int k=0;k<1000;++k) {
        if(strlen(r->text)<60) return 0;
        char *label=r->text+60;size_t n=strlen(label);
        while(n && isspace((unsigned char)label[n-1])) label[--n]=0;
        while(isspace((unsigned char)*label)) ++label;
        if(k==0 ? strcmp(label,"RINEX VERSION / TYPE")!=0 : !strcmp(label,"RINEX VERSION / TYPE")) return 0;
        if(!strcmp(label,"END OF HEADER")) return 1;
        unsigned mask=0;
        if(!strcmp(label,"ION ALPHA") || !strcmp(label,"ION BETA")) {
            mask=!strcmp(label,"ION ALPHA")?GNSS_RINEX_ALPHA:GNSS_RINEX_BETA;
            double *values=mask==GNSS_RINEX_ALPHA?h->iono_utc.alpha:h->iono_utc.beta;
            for(int j=0;j<4;++j) if(!field(r->text,2+12*j,12,0,values+j)) return 0;
        } else if(!strcmp(label,"DELTA-UTC: A0,A1,T,W")) {
            mask=GNSS_RINEX_UTC;double tot,week;
            if(!field(r->text,3,19,0,&h->iono_utc.a0) || !field(r->text,22,19,0,&h->iono_utc.a1)
               || !field(r->text,41,9,0,&tot) || !field(r->text,50,9,0,&week)
               || !integer(tot,0,604799) || !integer(week,0,1000000)) return 0;
            h->iono_utc.tot=(int32_t)tot;h->iono_utc.utc_week=(int32_t)week;
        } else if(!strcmp(label,"LEAP SECONDS")) {
            mask=GNSS_RINEX_LEAP;double leap;
            if(!field(r->text,0,6,0,&leap) || !integer(leap,-128,127)) return 0;
            h->iono_utc.delta_tls=(int32_t)leap;
        }
        if(h->present&mask) return 0;
        h->present|=mask;if(read_line(r)!=1) return 0;
    }
    return 0;
}
static int record(reader *r,gnss_ephemeris *e)
{
    gnss_gps_time toc;
    if(strlen(r->text)<79 || !calendar(r->text,&e->svid,&toc) || !blank(r->text+79)) return 0;
    e->toc=toc.tow;e->toc_week=toc.week;
    if(!field(r->text,22,19,0,&e->af0) || !field(r->text,41,19,0,&e->af1) || !field(r->text,60,19,0,&e->af2)) return 0;
    double x[7][4];
    for(int row=0;row<7;++row) {
        if(read_line(r)!=1) return 0;
        size_t n=strlen(r->text);
        if(n<3 || r->text[0]!=' ' || r->text[1]!=' ' || r->text[2]!=' ') return 0;
        if(n>79 && !blank(r->text+79)) return 0;
        for(int col=0;col<4;++col) if(!field(r->text,3+19*col,19,row==6,&x[row][col])) return 0;
    }
    if(!integer(x[0][0],0,255) || !integer(x[4][1],0,3) || !integer(x[4][2],0,1000000)
       || !integer(x[4][3],0,1) || !integer(x[5][1],0,63) || !integer(x[5][3],0,1023)) return 0;
    e->iode=(int32_t)x[0][0];e->crs=x[0][1];e->deltan=x[0][2];e->m0=x[0][3];
    e->cuc=x[1][0];e->ecc=x[1][1];e->cus=x[1][2];e->sqrta=x[1][3];
    e->toe=x[2][0];e->cic=x[2][1];e->omg0=x[2][2];e->cis=x[2][3];
    e->inc0=x[3][0];e->crc=x[3][1];e->aop=x[3][2];e->omgdot=x[3][3];
    e->idot=x[4][0];e->code_l2=(int32_t)x[4][1];e->week=(int32_t)x[4][2];e->l2_pflag=(int32_t)x[4][3];
    e->ura=x[5][0];e->health=(int32_t)x[5][1];e->tgd=x[5][2];e->iodc=(int32_t)x[5][3];
    const double transmission=x[6][0];
    if(!isnan(transmission) && transmission!=9.99999999999e8) {
        /* RINEX expresses this value relative to the week on orbit line 5.
         * Signed or >604800 values carry an adjacent-week transmission. */
        if(transmission < -604800 || transmission >= 1209600) return 0;
        int shift=(int)floor(transmission/604800.);
        e->transmission=(gnss_gps_time){e->week+shift,transmission-shift*604800.};
        if(!gnss_time_valid(e->transmission)) return 0;
        e->has_transmission_time=1;
    }
    return abs(e->week-e->toc_week)<=1 && e->toe>=0 && e->toe<604800 && e->sqrta>0 && e->ecc>=0 && e->ecc<1;
}
int gnss_rinex_read(const char *path,gnss_rinex_table *out,gnss_error *error)
{
    if(!path || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing RINEX input/output");
    FILE *file=fopen(path,"rb");if(!file) return gnss_fail(error,GNSS_E_IO,0,"Cannot open RINEX file");
    reader r={.file=file};gnss_rinex_table result={0};int rc=GNSS_E_FORMAT;
    const char *message="Invalid GPS RINEX2 header";
    if(!header(&r,&result.header)) goto fail;
    size_t capacity=0;int status;
    while((status=read_line(&r))==1) {
        if(blank(r.text)) continue;
        gnss_ephemeris e={0};
        if(!record(&r,&e)) {message="Invalid/truncated GPS RINEX2 record";goto fail;}
        if(result.count==100000) {rc=GNSS_E_CAPACITY;message="RINEX record limit exceeded";goto fail;}
        if(result.count==capacity) {
            size_t next=capacity?capacity*2:512;if(next>100000) next=100000;
            gnss_ephemeris *memory=realloc(result.records,next*sizeof(*memory));
            if(!memory) {rc=GNSS_E_MEMORY;message="Cannot allocate RINEX records";goto fail;}
            result.records=memory;capacity=next;
        }
        result.records[result.count++]=e;
    }
    if(status<0 || !result.count) {message="Malformed/empty RINEX input";goto fail;}
    if(fclose(file)) {free(result.records);return gnss_fail(error,GNSS_E_IO,r.number,"Cannot close RINEX file");}
    *out=result;return gnss_fail(error,0,0,"");
fail:
    fclose(file);free(result.records);return gnss_fail(error,rc,r.number,message);
}
void gnss_rinex_free(gnss_rinex_table *table)
{
    if(table) {free(table->records);memset(table,0,sizeof(*table));}
}
