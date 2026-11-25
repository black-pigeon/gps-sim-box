/* Export production-library results for independent MATLAB checking. */
#include <stdio.h>
#include <stdlib.h>
#include "gnss_navigation.h"
#define PI 3.14159265358979323846264338327950288
static void numbers(const double *x,int n)
{
    putchar('[');for(int k=0;k<n;++k) printf("%s%.17g",k?",":"",x[k]);putchar(']');
}
static void almanacs(const gnss_almanac_set *s)
{
    printf("{\"week\":%d,\"toa\":%.17g,\"raw_week\":%u,\"count\":%u,\"sv\":[",s->epoch.week,s->epoch.tow,s->raw_week,s->count);
    int first=1;
    for(int k=0;k<32;++k) {
        const gnss_almanac *a=&s->sv[k];if(!a->present) continue;
        printf("%s{\"svid\":%u,\"health\":%u,\"health6\":%u,\"config\":%u,\"as_flag\":%u,\"svn\":%u,\"ura_index\":%u,",
               first?"":",",a->svid,a->health8,a->health6,a->config,a->as_flag,a->svn,a->ura_index);first=0;
        printf("\"ecc\":%.17g,\"delta_i\":%.17g,\"omgdot\":%.17g,\"sqrta\":%.17g,\"omg0\":%.17g,\"aop\":%.17g,\"m0\":%.17g,\"af0\":%.17g,\"af1\":%.17g}",
               a->ecc,a->delta_i,a->omgdot,a->sqrta,a->omg0,a->aop,a->m0,a->af0,a->af1);
    }
    printf("]}");
}
static void utc(const gnss_iono_utc *io)
{
    printf("{\"ion_alpha\":");numbers(io->alpha,4);printf(",\"ion_beta\":");numbers(io->beta,4);
    printf(",\"utc\":{\"a0\":%.17g,\"a1\":%.17g,\"week\":%d,\"tot\":%d},\"leap_seconds\":%d}",io->a0,io->a1,io->utc_week,io->tot,io->delta_tls);
}
static int dataset(const char *name,const gnss_almanac_set *s,const gnss_iono_utc *io)
{
    gnss_page_bank pages;gnss_almanac_set back;gnss_iono_utc b;gnss_error error;
    gnss_interval v={{s->epoch.week,s->epoch.tow-60},{s->epoch.week,s->epoch.tow+60}};
    if(gnss_nav_build_pages(s,io,&v,&pages,&back,&b,&error)) {
        fprintf(stderr,"build: %s\n",error.message);return 1;
    }
    printf("{\"name\":\"%s\",\"almanac\":",name);almanacs(s);
    printf(",\"back_almanac\":");almanacs(&back);
    printf(",\"iono_utc\":");utc(io);printf(",\"back_utc\":");utc(&b);
    printf(",\"leap\":{\"week\":%d,\"dn\":%d,\"delta_tlsf\":%d},\"pages\":[",io->leap_week,io->dn,io->delta_tlsf);
    int first=1;
    for(int sf=4;sf<=5;++sf) for(int p=1;p<=25;++p) {
        if(!pages.page[sf-4][p-1].present) continue;
        uint32_t payload[8];
        if(gnss_nav_get_page(&pages,sf,p,s->epoch,payload,&error)) {fprintf(stderr,"get: %s\n",error.message);return 1;}
        printf("%s{\"sf\":%d,\"page\":%d,\"payload\":[",first?"":",",sf,p);first=0;
        for(int k=0;k<8;++k) printf("%s%u",k?",":"",payload[k]);
        printf("]}");
    }
    printf("]}");return 0;
}
int main(int argc,char **argv)
{
    if(argc!=2) return 1;
    gnss_almanac_set s={0};s.epoch=(gnss_gps_time){2191,147456};s.count=32;
    for(int k=0;k<32;++k) {
        unsigned h=(unsigned)(k*17+3)%256;
        s.sv[k]=(gnss_almanac){.present=1,.svid=(uint8_t)(k+1),.health8=h,.health6=(h>=32?32:0)+(h&31),.config=k%6,.as_flag=k%2,
            .ecc=(12345+k+.25)*0x1p-21,.delta_i=(-2345+k+.25)*PI*0x1p-19,
            .omgdot=(-20000+k-.25)*PI*0x1p-38,.sqrta=(10555555+k+.25)*0x1p-11,
            .omg0=(-1234567+k-.25)*PI*0x1p-23,.aop=(7654321-k+.25)*PI*0x1p-23,
            .m0=(-3456789+k-.25)*PI*0x1p-23,.af0=(-257+k-.5)*0x1p-20,.af1=(511-k+.5)*0x1p-38};
    }
    gnss_iono_utc io={{13.5*0x1p-30,-1.5*0x1p-27,-1.25*0x1p-24,2.25*0x1p-24},
        {57.25*2048.,-15.25*16384.,-1.25*65536.,17.25*65536.},
        -123456789.5*0x1p-30,-7654321.5*0x1p-50,2191,147456,18,2200,3,19};
    printf("{\"schema\":1,\"datasets\":[");if(dataset("synthetic32",&s,&io)) return 1;
    for(int k=0;k<32;++k) if(k!=24) s.sv[k].present=0;
    s.count=1;s.sv[24].health8=165;s.sv[24].health6=37;
    putchar(',');if(dataset("synthetic_sparse",&s,&io)) return 1;
    gnss_sem_options opt={{2446,61440},1024,302400,GNSS_SEM_ALL_DATA_BAD};gnss_error error;
    if(gnss_sem_read(argv[1],&opt,&s,&error)) {fprintf(stderr,"SEM: %s\n",error.message);return 1;}
    io.utc_week=2446;io.tot=61440;io.leap_week=2446;io.delta_tlsf=18;
    putchar(',');if(dataset("archived_sem",&s,&io)) return 1;
    printf("]}\n");return 0;
}
