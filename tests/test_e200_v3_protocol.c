#include <assert.h>
#include <string.h>
#include "e200_v3_protocol.h"

struct monitor { unsigned calls, full, timeout, bad_count, size; uint8_t *bytes; };
static int request(void *opaque, unsigned op, unsigned arg, uint32_t word, uint32_t *reply, gnss_error *error)
{
    struct monitor *m=opaque;
    unsigned call=m->calls++;
    if(call==m->timeout) {
        *error=(gnss_error){.code=GNSS_E_IO,.message="Timed out"};
        return GNSS_E_IO;
    }
    if(!call) {
        assert(op==E200_BEGIN && arg==(8192u|m->size) && !word);
        *reply=(m->full?E200_FULL:E200_MORE)<<24;
    } else {
        unsigned written=call*4u, at=written-4u;
        uint32_t expected=(uint32_t)m->bytes[at]|((uint32_t)m->bytes[at+1]<<8)|
            ((uint32_t)m->bytes[at+2]<<16)|((uint32_t)m->bytes[at+3]<<24);
        assert(op==E200_WORD && !arg && word==expected && written<=m->size);
        *reply=((written==m->size?E200_OK:E200_MORE)<<24)|(written-(call==m->bad_count?4u:0u));
    }
    return 0;
}

int main(void)
{
    gnss_wire_frame f={.kind=GNSS_FRAME_INIT,.channel_count=1,.event_count=1,
        .sample_rate_hz=7680000,.generation=9,.apply_sample=0,.end_sample=100,
        .channel={{.svid=1}},.event={{.sign=1}}};
    gnss_numeric_input input={.sample_rate_hz=7680000,.code_hz=1023000,.amplitude=.125};
    gnss_error e={0};
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,&e));
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];
    size_t size=0;
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&size,&e) && size==140);
    struct monitor m={.full=1,.timeout=99,.size=140,.bytes=bytes};
    struct e200_transport t={.request=request,.context=&m};
    assert(gnss_e200_v3_submit(&t,bytes,size,1,&e)==GNSS_E_CAPACITY && m.calls==1);
    m.calls=m.full=0;
    assert(!gnss_e200_v3_submit(&t,bytes,size,1,&e) && m.calls==36);
    m.calls=0;m.timeout=35;
    assert(gnss_e200_v3_submit(&t,bytes,size,1,&e)==GNSS_E_IO && m.calls==36);
    m.calls=0;m.timeout=99;m.bad_count=2;
    assert(gnss_e200_v3_submit(&t,bytes,size,1,&e)==GNSS_E_FORMAT && m.calls==3);
    m.calls=0;bytes[0]^=1;
    assert(gnss_e200_v3_submit(&t,bytes,size,1,&e)!=0 && m.calls==0);

    f.channel_count=8;f.event_count=64;
    for(unsigned slot=0;slot<8;++slot) {
        f.channel[slot]=(gnss_wire_channel){.slot=slot,.svid=slot+1,.value=f.channel[0].value};
        for(unsigned at=0;at<8;++at)
            f.event[at*8+slot]=(gnss_wire_event){.sample=at,.slot=slot,.sign=1};
    }
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&size,&e) && size==1708);
    m=(struct monitor){.timeout=999,.size=size,.bytes=bytes};
    assert(gnss_e200_v3_submit(&t,bytes,size,1,&e)==GNSS_E_RANGE && !m.calls);
    assert(!gnss_e200_v4_submit(&t,bytes,size,1,&e) && m.calls==428);
    m.calls=0;
    f.channel_count=2;f.event_count=10;
    for(unsigned at=2;at<10;++at) f.event[at]=(gnss_wire_event){.sample=at,.slot=0,.sign=-1};
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&size,&e));
    assert(gnss_e200_v4_submit(&t,bytes,size,1,&e)==GNSS_E_RANGE && !m.calls);
    f.event_count=2;f.channel[1].slot=f.event[1].slot=2;
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&size,&e));
    assert(gnss_e200_v4_submit(&t,bytes,size,1,&e)==GNSS_E_RANGE && !m.calls);
    return 0;
}
