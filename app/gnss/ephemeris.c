#include <math.h>
#include <stddef.h>
#include "gnss_ephemeris.h"
#include "navigation_internal.h"
typedef struct { size_t offset; int bits,sign; double lsb; } field;
#define F(name,bits,sign,lsb) {offsetof(gnss_ephemeris,name),bits,sign,lsb}
int gnss_eph_quantize(const gnss_ephemeris *e,gnss_ephemeris *out,gnss_error *error)
{
    if(!e || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing ephemeris input/output");
    static const field fields[]={
        F(tgd,8,1,0x1p-31),F(toc,16,0,16),F(af2,8,1,0x1p-55),F(af1,16,1,0x1p-43),F(af0,22,1,0x1p-31),
        F(crs,16,1,0x1p-5),F(deltan,16,1,GNSS_PI*0x1p-43),F(m0,32,1,GNSS_PI*0x1p-31),
        F(cuc,16,1,0x1p-29),F(ecc,32,0,0x1p-33),F(cus,16,1,0x1p-29),F(sqrta,32,0,0x1p-19),
        F(toe,16,0,16),F(cic,16,1,0x1p-29),F(omg0,32,1,GNSS_PI*0x1p-31),F(cis,16,1,0x1p-29),
        F(inc0,32,1,GNSS_PI*0x1p-31),F(crc,16,1,0x1p-5),F(aop,32,1,GNSS_PI*0x1p-31),
        F(omgdot,24,1,GNSS_PI*0x1p-43),F(idot,14,1,GNSS_PI*0x1p-43)};
    gnss_ephemeris back=*e;
    for(size_t i=0;i<sizeof(fields)/sizeof(*fields);++i) {
        const field *f=&fields[i];
        double x=*(const double *)((const char *)e+f->offset),q=round(x/f->lsb);
        double lo=f->sign?-ldexp(1.,f->bits-1):0,hi=ldexp(1.,f->bits-f->sign)-1;
        if(!isfinite(x) || !isfinite(q) || q<lo || q>hi)
            return gnss_fail(error,GNSS_E_RANGE,0,"Ephemeris field exceeds broadcast range");
        *(double *)((char *)&back+f->offset)=q*f->lsb;
    }
    if(e->svid<1 || e->svid>32 || e->week<0 || e->week>1000000 || e->toc_week!=e->week
       || e->iode<0 || e->iode>255 || e->iodc<0 || e->iodc>1023 || (e->iodc&255)!=e->iode
       || (e->iodc>=504 && e->iodc<=511) || (e->iodc>=752 && e->iodc<=767)
       || (e->iodc>=1008 && e->iodc<=1020) || (e->code_l2!=1 && e->code_l2!=2)
       || e->l2_pflag<0 || e->l2_pflag>1 || e->health<0 || e->health>63
       || e->toe!=e->toc || e->toe<0 || e->toe>604784 || back.toe>604784
       || e->ecc<0 || e->ecc>.03 || back.ecc>.03 || e->sqrta<2530 || e->sqrta>=8192
       || e->omgdot/GNSS_PI < -6.33e-7 || e->omgdot>0
       || !isfinite(e->ura) || (e->ura<=0 && e->ura!=-1))
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid ephemeris epoch, issue or metadata");
    *out=back;return gnss_fail(error,0,0,"");
}
int gnss_eph_age(const gnss_ephemeris *e,gnss_gps_time t,gnss_error *error)
{
    if(!gnss_time_valid(t)) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid normalized GPST");
    if(fabs(gnss_time_delta(t,(gnss_gps_time){e->week,e->toe}))>7200
       || fabs(gnss_time_delta(t,(gnss_gps_time){e->toc_week,e->toc}))>7200)
        return gnss_fail(error,GNSS_E_STALE,0,"Ephemeris outside two-hour age policy");
    return 0;
}
