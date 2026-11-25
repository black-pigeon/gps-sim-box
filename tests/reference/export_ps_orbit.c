#include <stdio.h>
#include <stdlib.h>
#include "gnss_orbit.h"
static void fail(gnss_error e) {fprintf(stderr,"%s\n",e.message);exit(1);}
static void ephemeris(const gnss_ephemeris *e)
{
#define I(name) printf("\"" #name "\":%d,",e->name)
#define D(name) printf("\"" #name "\":%.17g,",e->name)
    putchar('{');I(svid);I(week);I(toc_week);I(iode);I(iodc);I(code_l2);I(l2_pflag);I(health);
    D(toe);D(toc);D(tgd);D(af0);D(af1);D(af2);D(crs);D(deltan);D(m0);D(cuc);D(ecc);D(cus);D(sqrta);
    D(cic);D(omg0);D(cis);D(inc0);D(crc);D(aop);D(omgdot);D(idot);printf("\"ura\":%.17g}",e->ura);
#undef I
#undef D
}
static void vector(const double v[3]) {printf("[%.17g,%.17g,%.17g]",v[0],v[1],v[2]);}
int main(int argc,char **argv)
{
    if(argc!=2) return 1;
    gnss_error error;gnss_rinex_table table={0};
    if(gnss_rinex_read(argv[1],&table,&error)) fail(error);
    printf("{\"schema\":1,\"records\":[");
    for(size_t k=0;k<table.count;++k) {if(k) putchar(',');ephemeris(&table.records[k]);}
    printf("],\"quantized\":[");
    for(size_t k=0;k<table.count;++k) {
        gnss_ephemeris q;if(gnss_eph_quantize(&table.records[k],&q,&error)) fail(error);
        if(k) putchar(',');
        ephemeris(&q);
    }
    printf("],\"states\":[");int first=1;
    for(int sv=1;sv<=32;++sv) {
        const gnss_ephemeris *e=NULL;
        for(size_t k=0;k<table.count;++k) if(table.records[k].svid==sv) {e=&table.records[k];break;}
        if(!e) continue;
        for(int tick=0;tick<3;++tick) {
            gnss_gps_time t;gnss_satellite_state s;
            if(gnss_gps_time_add((gnss_gps_time){e->week,e->toe},123.45+tick*600,&t,&error)
               || gnss_satellite_state_at(e,t,&s,&error)) fail(error);
            printf("%s{\"svid\":%d,\"week\":%d,\"tow\":%.17g,\"position\":",first?"":",",sv,t.week,t.tow);first=0;
            vector(s.position_m);printf(",\"velocity\":");vector(s.velocity_mps);
            printf(",\"clock_s\":%.17g,\"clock_drift_sps\":%.17g}",s.clock_s,s.clock_drift_sps);
        }
    }
    printf("],\"ranges\":[");first=1;
    double rx[3]={6378137,0,0},vel[3]={1,-2,.5};
    for(int sv=1;sv<=32;++sv) {
        const gnss_ephemeris *e=NULL;
        for(size_t k=0;k<table.count;++k) if(table.records[k].svid==sv) {e=&table.records[k];break;}
        if(!e) continue;
        gnss_ephemeris q;gnss_range_result r;gnss_gps_time t;
        if(gnss_eph_quantize(e,&q,&error) || gnss_gps_time_add((gnss_gps_time){e->week,e->toe},123.45,&t,&error)
           || gnss_range_at(&q,t,rx,vel,&r,&error)) fail(error);
        printf("%s{\"svid\":%d,\"week\":%d,\"tow\":%.17g,\"geometric_m\":%.17g,\"pseudorange_m\":%.17g,\"rate_mps\":%.17g,\"doppler_hz\":%.17g,\"code_hz\":%.17g,\"signal_week\":%d,\"signal_tow\":%.17g}",first?"":",",sv,t.week,t.tow,r.geometric_m,r.pseudorange_m,r.pseudorange_rate_mps,r.doppler_hz,r.code_hz,r.signal_time.week,r.signal_time.tow);first=0;
    }
    printf("]}\n");gnss_rinex_free(&table);return 0;
}
