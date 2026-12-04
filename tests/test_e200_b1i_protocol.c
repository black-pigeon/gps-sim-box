#include <assert.h>
#include <string.h>
#include "e200_b1i_protocol.h"

static uint32_t word(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}

int main(void)
{
    gnss_bds_b1i_block b = {.first_sample=100, .end_sample=110, .count=2};
    for (unsigned i=0;i<2;i++) {
        b.lanes[i]=(gnss_bds_b1i_lane){.prn=(uint8_t)(1+62*i), .chip_q32=UINT64_C(2045)<<32,
            .chip_step_q32=UINT64_C(1)<<30, .carrier_q32=0x80000000u, .carrier_step_q32=0xffffffffu,
            .run_count=3, .runs={{100,102,1},{102,103,0},{103,110,0}}};
    }
    uint8_t data[E200_B1I_BYTES];
    size_t size=0;
    assert(e200_b1i_encode(&b,1,1310,1,data,&size)==GNSS_OK);
    assert(size==212 && !memcmp(data,"BDS1",4));
    assert(word(data+4)==0x10001 && word(data+20)==0x20002);
    assert(word(data+60)==2045 && word(data+68)==0x80000000u && word(data+76)==0x40000000u);
    assert(word(data+84)==0xffffffffu && word(data+104)==1);
    assert(word(data+200)==2 && word(data+204)==0x200002);
    assert(word(data+208)==gnss_wire_crc32(data,208));
    b.lanes[1].runs[1].first_sample++;
    assert(e200_b1i_encode(&b,1,1310,1,data,&size)==GNSS_E_FORMAT);
    assert(size==212 && word(data+208)==gnss_wire_crc32(data,208));
}
