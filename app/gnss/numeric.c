#include <math.h>
#include "gnss_numeric.h"
#include "navigation_internal.h"
int gnss_numeric_validate(const gnss_numeric *v,gnss_error *error)
{
    if(!v || v->code_phase>=GNSS_CODE_PERIOD || !v->code_step || v->code_step>(UINT64_C(1)<<63)
       || v->amplitude>32767 || v->carrier_step<-(INT64_C(1)<<60) || v->carrier_step>(INT64_C(1)<<60)
       || v->code_delta<-(INT64_C(1)<<21) || v->code_delta>(INT64_C(1)<<21)
       || v->carrier_delta<-(INT64_C(1)<<40) || v->carrier_delta>(INT64_C(1)<<40))
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid fixed-point GPS state");
    return gnss_fail(error,0,0,"");
}
int gnss_numeric_quantize(const gnss_numeric_input *x,gnss_numeric *out,gnss_error *error)
{
    if(!x || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing numeric input/output");
    if(x->sample_rate_hz<4000000 || x->sample_rate_hz>100000000
       || !isfinite(x->code_phase_chips) || x->code_phase_chips<0 || x->code_phase_chips>=1023
       || !isfinite(x->carrier_phase_cycles) || x->carrier_phase_cycles<0 || x->carrier_phase_cycles>=1
       || !isfinite(x->code_hz) || x->code_hz<1020000 || x->code_hz>1026000
       || !isfinite(x->carrier_hz) || fabs(x->carrier_hz)>20000
       || !isfinite(x->code_rate_hzps) || fabs(x->code_rate_hzps)>1
       || !isfinite(x->carrier_rate_hzps) || fabs(x->carrier_rate_hzps)>1000
       || !isfinite(x->amplitude) || x->amplitude<0 || x->amplitude>32767./32768.)
        return gnss_fail(error,GNSS_E_RANGE,0,"Input outside GPS numeric envelope");
    double fs=x->sample_rate_hz;
    double carrier_phase=round(ldexp(x->carrier_phase_cycles,64));
    gnss_numeric v={.code_epoch=x->code_epoch,
        .code_phase=(uint64_t)round(ldexp(x->code_phase_chips,32)),
        .carrier_phase=carrier_phase==0x1p64?0:(uint64_t)carrier_phase,
        .code_step=(uint64_t)round(ldexp(x->code_hz/fs,64)),
        .carrier_step=(int64_t)round(ldexp(x->carrier_hz/fs,64)),
        .code_delta=(int64_t)round(ldexp(x->code_rate_hzps/fs/fs,64)),
        .carrier_delta=(int64_t)round(ldexp(x->carrier_rate_hzps/fs/fs,64)),
        .amplitude=(uint16_t)round(x->amplitude*32768.)};
    if(v.code_phase==GNSS_CODE_PERIOD) {
        if(v.code_epoch==UINT64_MAX) return gnss_fail(error,GNSS_E_RANGE,0,"Code epoch overflow");
        ++v.code_epoch;v.code_phase=0;
    }
    *out=v;return gnss_fail(error,0,0,"");
}
int gnss_numeric_tick(gnss_numeric *value,gnss_error *error)
{
    int rc=gnss_numeric_validate(value,error);if(rc) return rc;
    gnss_numeric v=*value;
    uint64_t frac=(uint64_t)v.code_phase_low+(uint32_t)v.code_step;
    v.code_phase+=(v.code_step>>32)+(frac>>32);
    v.code_phase_low=(uint32_t)frac;
    if(v.code_phase>=GNSS_CODE_PERIOD) {
        if(v.code_epoch==UINT64_MAX) return gnss_fail(error,GNSS_E_RANGE,0,"Code epoch overflow");
        ++v.code_epoch;v.code_phase-=GNSS_CODE_PERIOD;
    }
    v.carrier_phase+=(uint64_t)v.carrier_step;
    /* Unsigned underflow appears above the validated maximum. A positive
     * sum cannot wrap because both operands are bounded by validation. */
    v.code_step+=(uint64_t)v.code_delta;
    v.carrier_step+=v.carrier_delta;
    if((rc=gnss_numeric_validate(&v,error))) return rc;
    *value=v;return gnss_fail(error,0,0,"");
}
int gnss_numeric_advance(gnss_numeric *value,uint64_t samples,gnss_error *error)
{
    int rc=gnss_numeric_validate(value,error);if(rc) return rc;
    if(value->code_delta || value->carrier_delta)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Fast advance requires constant rates");
    /* Quotient/remainder binary multiply, portable to ARM32 without int128.
     * Every intermediate remainder is below period and every quotient is
     * checked, including the carry from the initial phase. */
    uint64_t cycles=0,phase=value->code_phase,whole=0,rem=value->code_step>>32,n=samples;
    uint32_t phase_low=value->code_phase_low,rem_low=(uint32_t)value->code_step;
    while(n) {
        if(n&1) {
            uint64_t low=(uint64_t)phase_low+rem_low;
            uint64_t sum=phase+rem+(low>>32);
            uint64_t carry=sum>=GNSS_CODE_PERIOD;
            if(whole>UINT64_MAX-cycles || carry>UINT64_MAX-cycles-whole)
                return gnss_fail(error,GNSS_E_RANGE,0,"Code epoch overflow");
            cycles+=whole+carry;phase=sum%GNSS_CODE_PERIOD;phase_low=(uint32_t)low;
        }
        n>>=1;if(!n) break;
        uint64_t low=(uint64_t)rem_low*2;
        uint64_t sum=rem*2+(low>>32);
        uint64_t carry=sum>=GNSS_CODE_PERIOD;
        if(whole>(UINT64_MAX-carry)/2) return gnss_fail(error,GNSS_E_RANGE,0,"Code epoch overflow");
        whole=whole*2+carry;rem=sum%GNSS_CODE_PERIOD;rem_low=(uint32_t)low;
    }
    if(cycles>UINT64_MAX-value->code_epoch) return gnss_fail(error,GNSS_E_RANGE,0,"Code epoch overflow");
    value->code_epoch+=cycles;value->code_phase=phase;value->code_phase_low=phase_low;
    value->carrier_phase+=(uint64_t)value->carrier_step*samples;
    return gnss_fail(error,0,0,"");
}
int gnss_numeric_update(gnss_numeric *state,const gnss_numeric *update,gnss_error *error)
{
    int rc=gnss_numeric_validate(state,error);if(rc) return rc;
    if((rc=gnss_numeric_validate(update,error))) return rc;
    if(update->code_epoch || update->code_phase || update->code_phase_low || update->carrier_phase)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"UPDATE must not reload phase");
    state->code_step=update->code_step;state->carrier_step=update->carrier_step;
    state->code_delta=update->code_delta;state->carrier_delta=update->carrier_delta;state->amplitude=update->amplitude;
    return gnss_fail(error,0,0,"");
}
