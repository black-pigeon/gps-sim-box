#include <string.h>
#include "e200_b1i_protocol.h"

static void put32(uint8_t *p, uint32_t v)
{
    for(unsigned i=0;i<4;++i) p[i]=(uint8_t)(v>>(8*i));
}

static void put64(uint8_t *p, uint64_t v)
{
    put32(p,(uint32_t)v);
    put32(p+4,(uint32_t)(v>>32));
}

int e200_b1i_encode(const gnss_bds_b1i_block *b, uint32_t generation, unsigned amplitude,
                    int init, uint8_t out[E200_B1I_BYTES], size_t *length)
{
    if(!b || !out || !length) return GNSS_E_ARGUMENT;
    if(!generation || amplitude>32767 || !b->count || b->count>E200_B1I_LANES ||
       b->end_sample<=b->first_sample || b->end_sample-b->first_sample>768000)
        return GNSS_E_RANGE;
    uint64_t mask=0;
    for(unsigned i=0;i<b->count;++i) {
        const gnss_bds_b1i_lane *l=b->lanes+i;
        if(!l->prn || l->prn>63 || (mask & (UINT64_C(1)<<l->prn)) ||
           l->chip_q32>=(UINT64_C(2046)<<32) || !l->chip_step_q32 || l->chip_step_q32>UINT32_MAX ||
           !l->run_count || l->run_count>GNSS_BDS_B1I_BLOCK_RUNS) return GNSS_E_FORMAT;
        mask|=UINT64_C(1)<<l->prn;
        uint64_t pos=b->first_sample;
        for(unsigned j=0;j<l->run_count;++j) {
            const gnss_bds_nh_run *r=l->runs+j;
            if(r->first_sample!=pos || r->end_sample<=pos || r->end_sample>b->end_sample || r->negative>1)
                return GNSS_E_FORMAT;
            pos=r->end_sample;
        }
        if(pos!=b->end_sample) return GNSS_E_FORMAT;
    }
    const size_t base=40+80*b->count;
    memset(out,0,base);
    memcpy(out,"BDS1",4);
    put32(out+4,init?0x10001u:0x20001u);
    put32(out+12,7680000);
    put32(out+16,generation);
    put64(out+24,b->first_sample);
    put64(out+32,b->end_sample);
    unsigned next[E200_B1I_LANES];
    for(unsigned i=0;i<b->count;++i) {
        const gnss_bds_b1i_lane *l=b->lanes+i;
        uint8_t *p=out+40+80*i;
        put32(p,i|(uint32_t)l->prn<<8|amplitude<<16);
        put64(p+16,l->chip_q32);
        put32(p+28,l->carrier_q32);
        put32(p+36,(uint32_t)l->chip_step_q32);
        put32(p+44,l->carrier_step_q32);
        put32(p+64,l->runs[0].negative);
        next[i]=1;
    }
    size_t pos=base;
    for(;;) {
        uint64_t first=b->end_sample;
        unsigned selected=0;
        for(unsigned i=0;i<b->count;++i) {
            const gnss_bds_b1i_lane *l=b->lanes+i;
            while(next[i]<l->run_count && l->runs[next[i]].negative==l->runs[next[i]-1].negative) ++next[i];
            if(next[i]<l->run_count && l->runs[next[i]].first_sample<first) {
                first=l->runs[next[i]].first_sample;
                selected=i;
            }
        }
        if(first==b->end_sample) break;
        unsigned negative=b->lanes[selected].runs[next[selected]++].negative;
        put32(out+pos,(uint32_t)(first-b->first_sample)|negative<<20|selected<<21);
        pos+=4;
    }
    put32(out+8,(uint32_t)(pos+4));
    put32(out+20,b->count|(uint32_t)((pos-base)/4)<<16);
    put32(out+pos,gnss_wire_crc32(out,pos));
    *length=pos+4;
    return GNSS_OK;
}

int e200_b1i_submit(struct e200_transport *transport, const uint8_t *data, size_t size, gnss_error *error)
{
    if(!data || size<124 || size>E200_B1I_BYTES || size%4 || memcmp(data,"BDS1",4)) return GNSS_E_FORMAT;
    return e200_a3_submit_raw(transport,data,size,0,error);
}
