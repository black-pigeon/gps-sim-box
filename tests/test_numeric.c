#include <assert.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gnss_numeric.h"
static void phase_rounding(void)
{
    gnss_numeric_input x={.sample_rate_hz=4000000,.code_hz=1023000};
    gnss_numeric q;
    x.carrier_phase_cycles=0x1p-65;
    assert(!gnss_numeric_quantize(&x,&q,NULL) && q.carrier_phase==1);
    x.carrier_phase_cycles=nextafter(1.,0.);
    assert(!gnss_numeric_quantize(&x,&q,NULL) && q.carrier_phase==UINT64_MAX-2047);
}
static void code_slopes(void)
{
    const unsigned rates[]={4000000,100000000};
    for(unsigned k=0;k<sizeof(rates)/sizeof(rates[0]);++k) for(int sign=-1;sign<=1;sign+=2) {
        gnss_numeric_input x={.sample_rate_hz=rates[k],.code_hz=1023000,.code_rate_hzps=sign};
        gnss_numeric q;
        assert(!gnss_numeric_quantize(&x,&q,NULL));
        assert(sign*q.code_delta==(k?1845:1152922));
        const unsigned n=rates[k]/10;
        for(unsigned i=0;i<n;++i) assert(!gnss_numeric_tick(&q,NULL));
        const long double fs=rates[k];
        const long double exact=n*x.code_hz/fs+sign*(long double)n*(n-1)/(2*fs*fs);
        const long double actual=q.code_epoch*1023.L+ldexpl(q.code_phase,-32);
        assert(fabsl(actual-exact)<2e-6L);
    }
}
static void vector(void)
{
    gnss_numeric_input x={.sample_rate_hz=4194304,.code_hz=1023000,
        .carrier_hz=-2000,.code_phase_chips=1022.75,.carrier_phase_cycles=.25,.code_epoch=9};
    gnss_numeric q;
    for(int slope=-1;slope<=1;++slope) {
        x.code_rate_hzps=slope;x.carrier_rate_hzps=-slope*12;
        assert(!gnss_numeric_quantize(&x,&q,NULL));
        if(slope) for(unsigned i=0;i<409601;++i) assert(!gnss_numeric_tick(&q,NULL));
        else {
            q.code_step+=3;q.code_phase_low=123;
            assert(!gnss_numeric_advance(&q,UINT64_C(4194304)*172800+17,NULL));
        }
        printf("%" PRIu64 " %" PRIu64 " %" PRIu32 " %" PRIu64 " %" PRIu64 " %" PRId64 "\n",
            q.code_epoch,q.code_phase,q.code_phase_low,q.carrier_phase,q.code_step,q.carrier_step);
    }
}
int main(int argc,char **argv)
{
    if(argc==2 && !strcmp(argv[1],"--vector")) {vector();return 0;}

    phase_rounding();code_slopes();
    gnss_numeric_input x={.sample_rate_hz=7680000,.code_epoch=7,.code_phase_chips=1022.5,
        .carrier_phase_cycles=.25,.code_hz=1023000,.carrier_hz=-1000,.amplitude=.5};
    gnss_numeric q;gnss_error err;
    assert(!gnss_numeric_quantize(&x,&q,&err));
    assert(q.carrier_phase==UINT64_C(0x4000000000000000) && q.amplitude==16384);
    assert(q.code_phase==UINT64_C(4391604060160)); /* 2045 * 2^31 */
    gnss_numeric before=q;x.code_hz=NAN;
    assert(gnss_numeric_quantize(&x,&q,&err) && !memcmp(&q,&before,sizeof(q)));
    x.code_hz=1023000;
    gnss_numeric start=q;assert(!gnss_numeric_advance(&q,100,&err));
    assert(q.code_epoch==8 && q.carrier_phase==start.carrier_phase+(uint64_t)start.carrier_step*100);
    gnss_numeric update=q;update.code_epoch=0;update.code_phase=0;update.carrier_phase=0;update.code_phase_low=0;
    update.carrier_step=-update.carrier_step;update.amplitude=100;
    before=q;assert(!gnss_numeric_update(&q,&update,&err));
    assert(q.code_epoch==before.code_epoch && q.code_phase==before.code_phase && q.code_phase_low==before.code_phase_low && q.carrier_phase==before.carrier_phase);
    assert(q.carrier_step==update.carrier_step && q.amplitude==100);
    q=start;assert(!gnss_numeric_advance(&q,UINT64_C(7680000)*172800,&err));
    assert(q.code_epoch>UINT64_C(172000000));
    x.code_rate_hzps=.1;x.carrier_rate_hzps=-25;
    assert(!gnss_numeric_quantize(&x,&q,&err));start=q;
    for(unsigned k=0;k<100;++k) assert(!gnss_numeric_tick(&q,&err));
    assert(q.carrier_phase==start.carrier_phase+100*(uint64_t)start.carrier_step+4950*(uint64_t)start.carrier_delta);
    assert(q.carrier_step==start.carrier_step+100*start.carrier_delta);
    before=q;assert(gnss_numeric_advance(&q,2,&err) && !memcmp(&before,&q,sizeof(q)));
    q=start;q.code_epoch=UINT64_MAX;q.code_phase=(UINT64_C(1023)<<32)-1;
    before=q;assert(gnss_numeric_tick(&q,&err) && !memcmp(&q,&before,sizeof(q)));
    puts("GPS numeric quantization, continuous updates and 48-hour advance passed");
    return 0;
}
