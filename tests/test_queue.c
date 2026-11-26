#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gnss_queue.h"
static gnss_wire_frame frame(uint64_t first,unsigned kind)
{
    gnss_numeric_input x={.sample_rate_hz=7680000,.code_epoch=9,.code_phase_chips=1022.5,
        .carrier_phase_cycles=.25,.code_hz=1023000,.carrier_hz=-1000,.amplitude=.5};
    gnss_wire_frame f={.kind=kind,.sample_rate_hz=7680000,.generation=7,.channel_count=1,
        .event_count=2,.apply_sample=first,.end_sample=first+100};
    f.channel[0].slot=2;f.channel[0].svid=3;
    assert(!gnss_numeric_quantize(&x,&f.channel[0].value,NULL));
    if(kind==GNSS_FRAME_UPDATE) {
        f.channel[0].value.code_epoch=0;f.channel[0].value.code_phase=0;f.channel[0].value.carrier_phase=0;
        f.channel[0].value.carrier_step=-f.channel[0].value.carrier_step;
    }
    f.event[0]=(gnss_wire_event){first,2,1};f.event[1]=(gnss_wire_event){first+50,2,-1};
    return f;
}
static int push(gnss_queue *q,const gnss_wire_frame *f)
{
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];size_t length;
    assert(!gnss_wire_encode(f,bytes,sizeof(bytes),&length,NULL));
    return gnss_queue_push(q,bytes,length,NULL);
}
static void boundary_faults(gnss_queue *q)
{
    gnss_queue_sample out;
    gnss_queue_info info;
    gnss_wire_frame init=frame(UINT64_MAX-100,GNSS_FRAME_INIT);
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];size_t n;
    assert(!gnss_queue_reset(q,init.apply_sample,NULL));
    assert(!gnss_wire_encode(&init,bytes,sizeof(bytes),&n,NULL));
    memset(bytes+72,0,8);bytes[72]=1; /* invalid code step with valid CRC */
    uint32_t crc=gnss_wire_crc32(bytes,n-4);
    for(unsigned k=0;k<4;++k) bytes[n-4+k]=(uint8_t)(crc>>(8*k));
    assert(gnss_queue_push(q,bytes,n,NULL)==GNSS_E_RANGE);
    assert(!gnss_queue_get_info(q,&info,NULL) && !info.pending && !info.generation && !info.fault);
    assert(!push(q,&init));
    for(unsigned k=0;k<100;++k) {
        assert(!gnss_queue_tick(q,&out,NULL));
        assert(!out.silent && out.sample==UINT64_MAX-100+k);
    }
    assert(gnss_queue_tick(q,&out,NULL)==GNSS_E_RANGE && out.sample==UINT64_MAX && out.silent && !out.mask);
    assert(gnss_queue_tick(q,&out,NULL)==GNSS_E_RANGE && out.sample==UINT64_MAX && out.silent);
    assert(!gnss_queue_reset(q,0,NULL));
    init=frame(0,GNSS_FRAME_INIT);
    init.channel[0].value.code_epoch=UINT64_MAX;
    assert(!push(q,&init));
    for(unsigned k=0;k<3;++k) assert(!gnss_queue_tick(q,&out,NULL) && !out.silent);
    assert(gnss_queue_tick(q,&out,NULL)==GNSS_E_RANGE && out.sample==3 && out.silent && !out.mask);
    assert(!gnss_queue_get_info(q,&info,NULL) && info.state==GNSS_QUEUE_FAULT && info.sample==4);
}
static void terminal_frame(gnss_queue *q)
{
    gnss_queue_info info;
    gnss_queue_sample out;
    gnss_wire_frame f=frame(UINT64_MAX-200,GNSS_FRAME_INIT);
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];size_t length;
    assert(!gnss_queue_reset(q,f.apply_sample,NULL));
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&length,NULL));
    assert(!gnss_queue_push(q,bytes,length,NULL));
    f=frame(UINT64_MAX-100,GNSS_FRAME_UPDATE);
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&length,NULL));
    bytes[0]^=1;
    assert(gnss_queue_push_final(q,bytes,length,NULL)==GNSS_E_FORMAT);
    bytes[0]^=1;
    assert(!gnss_queue_push_final(q,bytes,length,NULL));
    assert(gnss_queue_push(q,bytes,length,NULL)==GNSS_E_STALE);
    for(unsigned i=0;i<200;++i) assert(!gnss_queue_tick(q,&out,NULL) && !out.silent);
    for(unsigned i=0;i<2;++i) {
        assert(!gnss_queue_tick(q,&out,NULL) && out.sample==UINT64_MAX && out.silent && !out.fault && !out.mask);
        assert(!gnss_queue_get_info(q,&info,NULL) && info.state==GNSS_QUEUE_DONE && !info.pending);
    }
    assert(!gnss_queue_reset(q,0,NULL));
    f=frame(0,GNSS_FRAME_INIT);assert(!push(q,&f));
}
int main(void)
{
    gnss_queue *q=NULL;assert(!gnss_queue_create(0,&q,NULL));
    gnss_queue_sample out;gnss_queue_info info;
    gnss_wire_frame init=frame(10,GNSS_FRAME_INIT),update=frame(110,GNSS_FRAME_UPDATE);
    assert(push(q,&update));assert(!push(q,&init));assert(!push(q,&update));
    gnss_wire_frame bad=frame(210,GNSS_FRAME_UPDATE);bad.generation=8;assert(push(q,&bad));
    bad=frame(211,GNSS_FRAME_UPDATE);assert(push(q,&bad));
    bad=frame(210,GNSS_FRAME_UPDATE);bad.channel[0].svid=4;assert(push(q,&bad));
    for(uint64_t k=0;k<10;++k) {assert(!gnss_queue_tick(q,&out,NULL));assert(out.sample==k && out.silent && !out.mask);}
    gnss_numeric expected=init.channel[0].value;
    for(uint64_t k=10;k<210;++k) {
        if(k==110) assert(!gnss_numeric_update(&expected,&update.channel[0].value,NULL));
        assert(!gnss_queue_tick(q,&out,NULL));
        assert(out.sample==k && !out.silent && out.mask==4 && out.svid[2]==3);
        assert(out.channel[2].carrier_phase==expected.carrier_phase && out.channel[2].code_phase==expected.code_phase);
        assert(out.channel[2].code_epoch==expected.code_epoch && out.channel[2].code_phase_low==expected.code_phase_low);
        assert(out.sign[2]==((k<60 || (k>=110 && k<160))?1:-1));
        assert(!gnss_numeric_tick(&expected,NULL));
    }
    assert(gnss_queue_tick(q,&out,NULL)==GNSS_E_STALE && out.silent && !out.mask && out.fault);
    assert(push(q,&init));assert(!gnss_queue_get_info(q,&info,NULL) && info.state==GNSS_QUEUE_FAULT);
    assert(!gnss_queue_reset(q,0,NULL));
    for(unsigned k=0;k<8;++k) {gnss_wire_frame f=frame(k*100,k?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT);assert(!push(q,&f));}
    bad=frame(800,GNSS_FRAME_UPDATE);assert(push(q,&bad)==GNSS_E_CAPACITY);
    assert(!gnss_queue_get_info(q,&info,NULL) && info.pending==8 && info.sample==0);
    assert(!gnss_queue_tick(q,&out,NULL));assert(!push(q,&bad));
    assert(!gnss_queue_reset(q,1000,NULL));init=frame(999,GNSS_FRAME_INIT);assert(push(q,&init));
    init=frame(1000,GNSS_FRAME_INIT);assert(!push(q,&init));
    assert(!gnss_queue_tick(q,&out,NULL) && out.sample==1000 && !out.silent);
    boundary_faults(q);terminal_frame(q);
    gnss_queue_free(q);
    puts("GPS queue atomicity, phase continuity, symbols, capacity and fault recovery passed");return 0;
}
