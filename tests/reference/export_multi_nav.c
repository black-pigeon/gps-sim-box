/* Test adapter for the unmodified MIT multi-sdr-gps-sim navigation core.
 * Angle inputs here are SEM semicircles: upstream comments say radians,
 * but eph2sbf divides by semicircle LSBs without PI. No SDR or network. */
#include <stdio.h>
#include "../../reference/multi-sdr-gps-sim-core/navmsg.h"

static void page(const unsigned long *words)
{
    putchar('[');
    for (int k=2;k<10;++k) printf("%s%lu",k==2?"":",",words[k]>>6);
    putchar(']');
}

int main(void)
{
    ephem_t eph={0}; ionoutc_t io={0}; almanac_gps_t alm={0};
    unsigned long sbf[N_SBF_PAGE][N_DWRD_SBF];
    io.vflg=true;
    io.alpha0=13*0x1p-30;io.alpha1=-1*0x1p-27;
    io.alpha2=-1*0x1p-24;io.alpha3=2*0x1p-24;
    io.beta0=57*2048.;io.beta1=-15*16384.;io.beta2=-1*65536.;io.beta3=17*65536.;
    io.A0=-123456789*0x1p-30;io.A1=-7654321*0x1p-50;
    io.tot=147456;io.wnt=2191;io.dtls=18;io.wnlsf=2200;io.dn=3;io.dtlsf=19;
    for (int k=0;k<32;++k) {
        almanac_prn_t *a=&alm.sv[k];
        a->valid=1;a->svid=k+1;a->toa.week=2191;a->toa.sec=147456;
        a->e=(12345+k)*0x1p-21;a->delta_i=(-2345+k)*0x1p-19;
        a->omegadot=(-20000+k)*0x1p-38;a->sqrta=(10555555+k)*0x1p-11;
        a->omega0=(-1234567+k)*0x1p-23;a->aop=(7654321-k)*0x1p-23;
        a->m0=(-3456789+k)*0x1p-23;a->af0=(-257+k)*0x1p-20;
        a->af1=(511-k)*0x1p-38;a->health=k;
    }
    eph2sbf(eph,io,&alm,NULL,sbf);
    printf("{\"iono_utc\":");page(sbf[3+17*2]);
    printf(",\"health4\":");page(sbf[3+24*2]);
    printf(",\"health5\":");page(sbf[4+24*2]);
    printf(",\"almanacs\":[");
    for (int k=0;k<32;++k) {
        int idx=k<24?4+k*2:3+(k<28?k-23:k-22)*2;
        if (k) putchar(',');
        page(sbf[idx]);
    }
    printf("]}\n");return 0;
}
