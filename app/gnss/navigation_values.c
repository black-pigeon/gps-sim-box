#include <math.h>
#include <stdio.h>
#include <string.h>
#include "navigation_internal.h"
int gnss_fail(gnss_error *e,int code,size_t line,const char *message)
{
    if(e) { e->code=code;e->line=line;snprintf(e->message,sizeof(e->message),"%s",message); }
    return code;
}
int gnss_time_valid(gnss_gps_time t)
{
    return t.week>=0 && t.week<=1000000 && isfinite(t.tow) && t.tow>=0 && t.tow<604800;
}
double gnss_time_delta(gnss_gps_time a,gnss_gps_time b)
{
    return ((double)a.week-b.week)*604800.+a.tow-b.tow;
}
int gnss_validate_interval(gnss_interval v,gnss_error *e)
{
    if(!gnss_time_valid(v.start_time) || !gnss_time_valid(v.end_time)
       || gnss_time_delta(v.end_time,v.start_time)<=0)
        return gnss_fail(e,GNSS_E_ARGUMENT,0,"Expected normalized nonempty GPST interval");
    return 0;
}
int gnss_week_in_interval(int32_t week,gnss_interval v,gnss_error *e)
{
    if(week<0 || week>1000000 || fabs((double)week-v.start_time.week)>127
       || fabs((double)week-v.end_time.week)>127)
        return gnss_fail(e,GNSS_E_WEEK,0,"Eight-bit reference week ambiguous in interval");
    return 0;
}
static int quantize(double in,int bits,int sign,double lsb,double *out)
{
    double q=round(in/lsb),lo=sign?-ldexp(1.,bits-1):0.,hi=ldexp(1.,bits-sign)-1;
    if(!isfinite(in) || !isfinite(q) || q<lo || q>hi) return GNSS_E_RANGE;
    *out=q*lsb;return 0;
}
int gnss_validate_set(const gnss_almanac_set *s,gnss_almanac_set *back,gnss_error *e)
{
    if(!gnss_time_valid(s->epoch) || s->epoch.tow>602112 || fmod(s->epoch.tow,4096)!=0)
        return gnss_fail(e,GNSS_E_RANGE,0,"Invalid full almanac week/toa");
    *back=*s;unsigned count=0;
    for(unsigned k=0;k<32;++k) {
        const gnss_almanac *a=&s->sv[k];gnss_almanac *b=&back->sv[k];
        if(a->present>1) return gnss_fail(e,GNSS_E_RANGE,0,"Invalid presence flag");
        if(!a->present) continue;
        ++count;
        if(a->svid!=k+1 || a->svn>255 || a->config>5 || a->as_flag>1 || a->health6>63 || a->ura_index>15
           || a->health6!=((a->health8>=32?32:0)+(a->health8&31)))
            return gnss_fail(e,GNSS_E_RANGE,0,"Invalid SV/configuration/health metadata");
        if(a->ecc<0 || a->ecc>.03 || a->sqrta<2530 || a->sqrta>=8192
           || a->omgdot/GNSS_PI < -1.19e-7 || a->omgdot>0
           || quantize(a->ecc,16,0,0x1p-21,&b->ecc)
           || quantize(a->delta_i,16,1,GNSS_PI*0x1p-19,&b->delta_i)
           || quantize(a->omgdot,16,1,GNSS_PI*0x1p-38,&b->omgdot)
           || quantize(a->sqrta,24,0,0x1p-11,&b->sqrta)
           || quantize(a->omg0,24,1,GNSS_PI*0x1p-23,&b->omg0)
           || quantize(a->aop,24,1,GNSS_PI*0x1p-23,&b->aop)
           || quantize(a->m0,24,1,GNSS_PI*0x1p-23,&b->m0)
           || quantize(a->af0,11,1,0x1p-20,&b->af0)
           || quantize(a->af1,11,1,0x1p-38,&b->af1) || b->ecc>.03)
            return gnss_fail(e,GNSS_E_RANGE,0,"Almanac outside broadcast range");
    }
    if(count!=s->count) return gnss_fail(e,GNSS_E_RANGE,0,"Almanac count/presence mismatch");
    return 0;
}
int gnss_validate_utc(const gnss_iono_utc *io,gnss_iono_utc *back,gnss_error *e)
{
    static const double lsb_a[]={0x1p-30,0x1p-27,0x1p-24,0x1p-24};
    static const double lsb_b[]={2048,16384,65536,65536};
    *back=*io;
    for(int k=0;k<4;++k)
        if(quantize(io->alpha[k],8,1,lsb_a[k],&back->alpha[k])
           || quantize(io->beta[k],8,1,lsb_b[k],&back->beta[k]))
            return gnss_fail(e,GNSS_E_RANGE,0,"Invalid ionosphere coefficients");
    if(quantize(io->a0,32,1,0x1p-30,&back->a0) || quantize(io->a1,24,1,0x1p-50,&back->a1)
       || io->tot<0 || io->tot>602112 || io->tot%4096 || io->dn<1 || io->dn>7
       || io->delta_tls < -128 || io->delta_tls>127 || io->delta_tlsf < -128 || io->delta_tlsf>127
       || io->utc_week<0 || io->utc_week>1000000 || io->leap_week<0 || io->leap_week>1000000)
        return gnss_fail(e,GNSS_E_RANGE,0,"Invalid UTC/leap fields");
    return 0;
}
