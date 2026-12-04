#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "gnss_orbit.h"
#define PI 3.14159265358979323846264338327950288
static void invalid_file(const char *path,const char *content)
{
    FILE *f=fopen(path,"wb");assert(f);assert(fputs(content,f)>=0);assert(!fclose(f));
    gnss_rinex_table out={0},before=out;gnss_error error;
    assert(gnss_rinex_read(path,&out,&error)!=0);assert(!memcmp(&out,&before,sizeof(out)));
}
int main(int argc,char **argv)
{
    assert(argc==3);gnss_rinex_table table={0};gnss_error err;
    assert(!gnss_rinex_read(argv[1],&table,&err));assert(table.count==422);
    assert(table.header.present==15 && table.header.iono_utc.utc_week==2191 && table.header.iono_utc.delta_tls==18);
    assert(table.records[0].week==2190 && table.records[0].toc==518400 && table.records[0].svid==1);
    for(size_t k=0;k<table.count;++k) {
        gnss_ephemeris q;assert(!gnss_eph_quantize(&table.records[k],&q,&err));
        gnss_satellite_state state;
        assert(!gnss_satellite_state_at(&q,(gnss_gps_time){q.week,q.toe},&state,&err));
        assert(isfinite(state.position_m[0]) && isfinite(state.clock_s));
    }
    gnss_ephemeris circle={.week=2190,.toc_week=2190,.svid=1,.toe=0,.toc=0,.sqrta=sqrt(26560000),.ura=2,.code_l2=1};
    gnss_satellite_state s;
    assert(!gnss_satellite_state_at(&circle,(gnss_gps_time){2190,0},&s,&err));
    assert(fabs(s.position_m[0]-26560000)<1e-7 && s.position_m[1]==0 && s.position_m[2]==0);
    double n=sqrt(3.986005e14/pow(26560000.,3));
    assert(fabs(s.velocity_mps[1]-26560000*(n-7.2921151467e-5))<1e-9);
    double rx[3]={6378137,0,0},vel[3]={0};gnss_range_result r;
    circle.toe=circle.toc=100;
    assert(!gnss_range_at(&circle,(gnss_gps_time){2190,100},rx,vel,&r,&err));
    assert(r.geometric_m>20000000 && r.geometric_m<20300000 && r.code_hz>1022999 && r.code_hz<1023001);
    assert(r.signal_time.tow<100 && r.transmit_time.tow==r.signal_time.tow);
    gnss_satellite_state before=s;
    assert(gnss_satellite_state_at(&circle,(gnss_gps_time){2191,100},&s,&err)==GNSS_E_STALE);
    assert(!memcmp(&s,&before,sizeof(s)));
    gnss_range_result previous_range=r;
    assert(gnss_range_at(&circle,(gnss_gps_time){2191,100},rx,vel,&r,&err)==GNSS_E_STALE);
    assert(!memcmp(&r,&previous_range,sizeof(r)));
    circle.ecc=NAN;assert(gnss_satellite_state_at(&circle,(gnss_gps_time){2190,100},&s,&err));
    assert(gnss_range_at(&circle,(gnss_gps_time){2190,100},rx,vel,&r,&err));
    assert(!memcmp(&r,&previous_range,sizeof(r)));
    char path[1024];snprintf(path,sizeof(path),"%s/rinex-test-XXXXXX",argv[2]);int fd=mkstemp(path);assert(fd>=0);close(fd);
    invalid_file(path,"");invalid_file(path,"     3              NAVIGATION DATA                         RINEX VERSION / TYPE\n");
    invalid_file(path,"     2              NAVIGATION DATA                         RINEX VERSION / TYPE\n                                                            END OF HEADER\n");
    invalid_file(path,"     2              NAVIGATION DATA                         RINEX VERSION / TYPE\n    18                                                      LEAP SECONDS\n    18                                                      LEAP SECONDS\n                                                            END OF HEADER\n");
    FILE *original=fopen(argv[1],"rb");assert(original);
    assert(!fseek(original,0,SEEK_END));long bytes=ftell(original);assert(bytes>0);rewind(original);
    char *text=malloc((size_t)bytes+1);assert(text);assert(fread(text,1,(size_t)bytes,original)==(size_t)bytes);
    text[bytes]=0;fclose(original);
    char *label=strstr(text,"RINEX VERSION / TYPE");assert(label);memcpy(label,"COMMENT             ",20);
    invalid_file(path,text);memcpy(label,"RINEX VERSION / TYPE",20);
    char type[20];memcpy(type,text+20,20);memcpy(text+20,"OBSERVATION DATA    ",20);
    invalid_file(path,text);memcpy(text+20,type,20);
    char *first_end=strchr(text,'\n');assert(first_end);
    size_t first_length=(size_t)(first_end-text)+1;
    char *duplicate=malloc((size_t)bytes+first_length+1);assert(duplicate);
    memcpy(duplicate,text,first_length);memcpy(duplicate+first_length,text,(size_t)bytes+1);
    invalid_file(path,duplicate);free(duplicate);
    char *record=strchr(strstr(text,"END OF HEADER"),'\n')+1;
    char *last=record;
    for(unsigned row=0;row<7;++row) {last=strchr(last,'\n');assert(last);++last;}
    const struct {const char *field;int known,week;double tow;} transmission_cases[]={
        {"-18",1,2189,604782}, {"604818",1,2191,18}, {"0",1,2190,0},
        {"",0,0,0}, {"9.99999999999E+08",0,0,0},
    };
    for(unsigned i=0;i<sizeof(transmission_cases)/sizeof(*transmission_cases);++i) {
        char field[20];assert(snprintf(field,sizeof(field),"%19s",transmission_cases[i].field)==19);
        memcpy(last+3,field,19);
        FILE *file=fopen(path,"wb");assert(file && fputs(text,file)>=0 && !fclose(file));
        gnss_rinex_table changed={0};assert(!gnss_rinex_read(path,&changed,&err));
        const gnss_ephemeris *first=changed.records;
        assert(first->has_transmission_time==transmission_cases[i].known);
        assert(first->transmission.week==transmission_cases[i].week && first->transmission.tow==transmission_cases[i].tow);
        gnss_rinex_free(&changed);
    }
    char *orbit=strchr(record,'\n')+1;memcpy(orbit,"BAD",3);invalid_file(path,text);free(text);
    assert(!unlink(path));gnss_rinex_free(&table);assert(!table.records && !table.count);
    puts("PS RINEX, orbit, clock and propagation tests passed");return 0;
}
