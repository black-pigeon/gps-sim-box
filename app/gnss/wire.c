#include <math.h>
#include <string.h>
#include "gnss_wire.h"
#include "navigation_internal.h"
uint32_t gnss_wire_crc32(const uint8_t *bytes,size_t length)
{
    uint32_t crc=UINT32_MAX;
    for(size_t i=0;i<length;++i) {
        crc^=bytes[i];
        for(unsigned k=0;k<8;++k) crc=(crc>>1)^((crc&1)?UINT32_C(0xedb88320):0);
    }
    return crc^UINT32_MAX;
}
/* First constrain the initial steps and slopes against the declared clock.
 * Then check the one-past-end state, which tick computes before switching
 * frames. Linear steps reach their extrema at one of the two endpoints. */
static int window_rates(const gnss_numeric *v,uint32_t fs,uint64_t count,gnss_error *error)
{
    double rate=fs;
    int64_t code_min=(int64_t)round(ldexp(1020000./rate,64));
    int64_t code_max=(int64_t)round(ldexp(1026000./rate,64));
    int64_t carrier_max=(int64_t)round(ldexp(20000./rate,64));
    int64_t code_slope=(int64_t)round(ldexp(1./rate/rate,64));
    int64_t carrier_slope=(int64_t)round(ldexp(1000./rate/rate,64));
    if(v->code_step<(uint64_t)code_min || v->code_step>(uint64_t)code_max
       || v->carrier_step < -carrier_max || v->carrier_step>carrier_max
       || v->code_delta < -code_slope || v->code_delta>code_slope
       || v->carrier_delta < -carrier_slope || v->carrier_delta>carrier_slope)
        return gnss_fail(error,GNSS_E_RANGE,0,"Initial steps/slopes outside frame sample-rate envelope");
    /* Each slope contributes at most half a fixed-point unit per sample;
     * 2048 units cover conversion of both endpoint steps through binary64. */
    int64_t rounding=2048+(int64_t)((count+1)/2);
    int64_t code_end=(int64_t)v->code_step+v->code_delta*(int64_t)count;
    int64_t carrier_end=v->carrier_step+v->carrier_delta*(int64_t)count;
    if(code_end<code_min-rounding || code_end>code_max+rounding
       || carrier_end < -carrier_max-rounding || carrier_end>carrier_max+rounding)
        return gnss_fail(error,GNSS_E_RANGE,0,"Steps outside frame sample-rate envelope at window end");
    return 0;
}
int gnss_wire_validate(const gnss_wire_frame *f,gnss_error *error)
{
    if(!f || (f->kind!=GNSS_FRAME_INIT && f->kind!=GNSS_FRAME_UPDATE)
       || !f->generation || f->sample_rate_hz<4000000 || f->sample_rate_hz>100000000
       || f->channel_count<1 || f->channel_count>GNSS_WIRE_CHANNELS || f->event_count>512
       || f->event_count<f->channel_count || f->end_sample<=f->apply_sample
       || f->end_sample-f->apply_sample>f->sample_rate_hz/10)
        return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid GPS frame header/window");
    unsigned mask=0,initial=0;uint32_t prns=0;
    for(unsigned k=0;k<f->channel_count;++k) {
        const gnss_wire_channel *c=&f->channel[k];
        if(c->slot>=GNSS_WIRE_CHANNELS || c->svid<1 || c->svid>32 || (mask&(1u<<c->slot))
           || (prns&(1u<<(c->svid-1))) || (k && c->slot<=f->channel[k-1].slot))
            return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid/duplicate GPS channel");
        int rc=gnss_numeric_validate(&c->value,error);if(rc) return rc;
        if(c->value.code_phase_low)
            return gnss_fail(error,GNSS_E_FORMAT,0,"Frame must not carry internal code phase residue");
        rc=window_rates(&c->value,f->sample_rate_hz,f->end_sample-f->apply_sample,error);if(rc) return rc;
        if(f->kind==GNSS_FRAME_UPDATE && (c->value.code_epoch || c->value.code_phase || c->value.carrier_phase))
            return gnss_fail(error,GNSS_E_FORMAT,0,"UPDATE contains phase reload");
        mask|=1u<<c->slot;prns|=1u<<(c->svid-1);
    }
    for(unsigned k=0;k<f->event_count;++k) {
        const gnss_wire_event *v=&f->event[k];
        if(v->slot>=GNSS_WIRE_CHANNELS || !(mask&(1u<<v->slot)) || (v->sign!=1 && v->sign!=-1)
           || v->sample<f->apply_sample || v->sample>=f->end_sample
           || (k && (v->sample<f->event[k-1].sample ||
               (v->sample==f->event[k-1].sample && v->slot<=f->event[k-1].slot))))
            return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid/unordered symbol event");
        if(v->sample==f->apply_sample) initial|=1u<<v->slot;
    }
    if(initial!=mask) return gnss_fail(error,GNSS_E_MISSING,0,"Missing channel initial symbol");
    return gnss_fail(error,0,0,"");
}
static void put(uint8_t *p,uint64_t v,unsigned n) {for(unsigned k=0;k<n;++k) p[k]=(uint8_t)(v>>(8*k));}
static uint64_t get(const uint8_t *p,unsigned n) {uint64_t v=0;for(unsigned k=0;k<n;++k) v|=(uint64_t)p[k]<<(8*k);return v;}
/* Avoid implementation-defined conversion of unsigned values above INT64_MAX. */
static int64_t signed64(uint64_t v) {return v<=INT64_MAX?(int64_t)v:-1-(int64_t)(UINT64_MAX-v);}
static int zeros(const uint8_t *p,size_t n) {for(size_t k=0;k<n;++k) if(p[k]) return 0;return 1;}
int gnss_wire_encode(const gnss_wire_frame *f,uint8_t *b,size_t capacity,size_t *length,gnss_error *error)
{
    if(!b || !length) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing wire output");
    int rc=gnss_wire_validate(f,error);if(rc) return rc;
    size_t n=44+80*f->channel_count+16*f->event_count;
    if(capacity<n) return gnss_fail(error,GNSS_E_CAPACITY,0,"Wire buffer too small");
    /* No further failure after validation, so commit directly. */
    memset(b,0,n);memcpy(b,"GPS1",4);put(b+4,1,2);put(b+6,f->kind,2);put(b+8,n,4);
    put(b+12,f->sample_rate_hz,4);put(b+16,f->generation,4);put(b+20,f->channel_count,2);
    put(b+22,f->event_count,2);put(b+24,f->apply_sample,8);put(b+32,f->end_sample,8);
    for(unsigned k=0;k<f->channel_count;++k) {
        uint8_t *p=b+40+80*k;const gnss_wire_channel *c=&f->channel[k];const gnss_numeric *v=&c->value;
        p[0]=c->slot;p[1]=c->svid;put(p+2,v->amplitude,2);
        put(p+8,v->code_epoch,8);put(p+16,v->code_phase,8);put(p+24,v->carrier_phase,8);
        put(p+32,v->code_step,8);put(p+40,(uint64_t)v->carrier_step,8);
        put(p+48,(uint64_t)v->code_delta,8);put(p+56,(uint64_t)v->carrier_delta,8);
    }
    for(unsigned k=0;k<f->event_count;++k) {
        uint8_t *p=b+40+80*f->channel_count+16*k;const gnss_wire_event *v=&f->event[k];
        put(p,v->sample,8);p[8]=v->slot;p[9]=v->sign==1?1:255;
    }
    put(b+n-4,gnss_wire_crc32(b,n-4),4);*length=n;return gnss_fail(error,0,0,"");
}
int gnss_wire_decode(const uint8_t *b,size_t n,gnss_wire_frame *out,gnss_error *error)
{
    if(!b || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing wire input/output");
    if(n<44 || n>GNSS_WIRE_MAX_BYTES || memcmp(b,"GPS1",4) || get(b+4,2)!=1 || get(b+8,4)!=n
       || get(b+n-4,4)!=gnss_wire_crc32(b,n-4))
        return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid wire length/version/CRC");
    gnss_wire_frame f={.kind=(uint16_t)get(b+6,2),.sample_rate_hz=(uint32_t)get(b+12,4),
        .generation=(uint32_t)get(b+16,4),.channel_count=(uint16_t)get(b+20,2),.event_count=(uint16_t)get(b+22,2),
        .apply_sample=get(b+24,8),.end_sample=get(b+32,8)};
    if(f.channel_count>GNSS_WIRE_CHANNELS || f.event_count>512 || n!=44+80*(size_t)f.channel_count+16*(size_t)f.event_count)
        return gnss_fail(error,GNSS_E_FORMAT,0,"Wire counts disagree with length");
    for(unsigned k=0;k<f.channel_count;++k) {
        const uint8_t *p=b+40+80*k;gnss_wire_channel *c=&f.channel[k];gnss_numeric *v=&c->value;
        if(!zeros(p+4,4) || !zeros(p+64,16)) return gnss_fail(error,GNSS_E_FORMAT,0,"Nonzero channel reserved bytes");
        c->slot=p[0];c->svid=p[1];v->amplitude=(uint16_t)get(p+2,2);
        v->code_epoch=get(p+8,8);v->code_phase=get(p+16,8);v->carrier_phase=get(p+24,8);v->code_step=get(p+32,8);
        v->carrier_step=signed64(get(p+40,8));v->code_delta=signed64(get(p+48,8));v->carrier_delta=signed64(get(p+56,8));
    }
    for(unsigned k=0;k<f.event_count;++k) {
        const uint8_t *p=b+40+80*f.channel_count+16*k;
        if(!zeros(p+10,6) || (p[9]!=1 && p[9]!=255)) return gnss_fail(error,GNSS_E_FORMAT,0,"Invalid wire event/reserved bytes");
        f.event[k]=(gnss_wire_event){get(p,8),p[8],p[9]==1?1:-1};
    }
    int rc=gnss_wire_validate(&f,error);if(rc) return rc;
    *out=f;return gnss_fail(error,0,0,"");
}
