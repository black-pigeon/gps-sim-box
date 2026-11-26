#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "gnss_wire.h"
static void check_vector(const char *path)
{
    gnss_wire_frame f={.kind=GNSS_FRAME_INIT,.sample_rate_hz=4194304,.generation=0x12345678,
        .channel_count=2,.event_count=3,.apply_sample=UINT64_C(0x102030405),.end_sample=UINT64_C(0x102030505)};
    gnss_numeric_input x={.sample_rate_hz=f.sample_rate_hz,.code_hz=1023000,.carrier_hz=-2000,
        .code_rate_hzps=-1,.carrier_rate_hzps=12,.amplitude=.5,
        .code_epoch=UINT64_C(0x201030405),.code_phase_chips=1022.75,.carrier_phase_cycles=.25};
    f.channel[0].slot=1;f.channel[0].svid=3;
    assert(!gnss_numeric_quantize(&x,&f.channel[0].value,NULL));
    f.channel[1].slot=6;f.channel[1].svid=32;
    x.code_rate_hzps=1;x.carrier_rate_hzps=-12;x.carrier_hz=2000;x.amplitude=.25;
    assert(!gnss_numeric_quantize(&x,&f.channel[1].value,NULL));
    f.event[0]=(gnss_wire_event){f.apply_sample,1,-1};
    f.event[1]=(gnss_wire_event){f.apply_sample,6,1};
    f.event[2]=(gnss_wire_event){f.apply_sample+100,1,1};
    uint8_t expected[GNSS_WIRE_MAX_BYTES],actual[GNSS_WIRE_MAX_BYTES];size_t n;
    FILE *fp=fopen(path,"rb");assert(fp);
    size_t size=fread(expected,1,sizeof(expected),fp);assert(feof(fp) && !ferror(fp));assert(!fclose(fp));
    assert(!gnss_wire_encode(&f,actual,sizeof(actual),&n,NULL));
    assert(n==size && !memcmp(expected,actual,n));
    gnss_wire_frame decoded;
    assert(!gnss_wire_decode(expected,size,&decoded,NULL));
    assert(decoded.channel[0].value.code_delta==-1048576 && decoded.channel[1].value.carrier_delta==-12582912);
    assert(!gnss_wire_encode(&decoded,actual,sizeof(actual),&n,NULL));
    assert(n==size && !memcmp(expected,actual,n));
}
int main(int argc,char **argv)
{
    if(argc==2) {check_vector(argv[1]);return 0;}

    assert(gnss_wire_crc32((const uint8_t *)"123456789",9)==0xcbf43926);
    gnss_wire_frame f={.kind=GNSS_FRAME_INIT,.sample_rate_hz=7680000,.generation=42,
        .channel_count=1,.event_count=2,.apply_sample=100,.end_sample=1000};
    f.channel[0].svid=3;
    gnss_numeric_input input={.sample_rate_hz=f.sample_rate_hz,.code_hz=1023000,.amplitude=.5};
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    f.event[0]=(gnss_wire_event){.sample=100,.slot=0,.sign=1};
    f.event[1]=(gnss_wire_event){.sample=600,.slot=0,.sign=-1};
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];size_t length=0;gnss_error error;
    assert(!gnss_wire_encode(&f,bytes,sizeof(bytes),&length,&error));
    assert(length==156 && !memcmp(bytes,"GPS1\1\0\1\0\234\0\0\0",12));
    gnss_wire_frame out;assert(!gnss_wire_decode(bytes,length,&out,&error));
    assert(out.generation==42 && out.event[1].sign==-1 && out.channel[0].svid==3);
    gnss_wire_frame before=out;bytes[24]^=1;
    assert(gnss_wire_decode(bytes,length,&out,&error) && !memcmp(&out,&before,sizeof(out)));
    bytes[24]^=1;bytes[44]=1;
    uint32_t crc=gnss_wire_crc32(bytes,length-4);
    for(unsigned k=0;k<4;++k) bytes[length-4+k]=(uint8_t)(crc>>(8*k));
    assert(gnss_wire_decode(bytes,length,&out,&error));
    f.kind=GNSS_FRAME_UPDATE;f.channel[0].value.carrier_phase=1;
    assert(gnss_wire_validate(&f,&error));f.channel[0].value.carrier_phase=0;
    assert(!gnss_wire_validate(&f,&error));
    f.event[0].sample=101;assert(gnss_wire_validate(&f,&error));f.event[0].sample=100;
    f.event[1].slot=1;assert(gnss_wire_validate(&f,&error));f.event[1].slot=0;
    f.event[1].sample=100;assert(gnss_wire_validate(&f,&error));f.event[1].sample=1000;
    assert(gnss_wire_validate(&f,&error));f.event[1].sample=600;
    f.channel_count=2;f.channel[1]=f.channel[0];assert(gnss_wire_validate(&f,&error));
    f.channel_count=1;
    gnss_numeric original=f.channel[0].value;
    f.channel[0].value.code_step=1;assert(gnss_wire_validate(&f,&error)==GNSS_E_RANGE);
    f.channel[0].value=original;f.channel[0].value.carrier_step=INT64_C(1)<<60;
    assert(gnss_wire_validate(&f,&error)==GNSS_E_RANGE);
    input.sample_rate_hz=f.sample_rate_hz=100000000;
    f.end_sample=f.apply_sample+f.sample_rate_hz/10;
    input.code_hz=1026000;input.code_rate_hzps=1;
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    assert(gnss_wire_validate(&f,&error)==GNSS_E_RANGE); /* valid start, invalid end */
    input.code_rate_hzps=-1;
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    assert(!gnss_wire_validate(&f,&error));
    input.code_hz=1023000;input.code_rate_hzps=0;input.carrier_hz=-20000;input.carrier_rate_hzps=-1000;
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    assert(gnss_wire_validate(&f,&error)==GNSS_E_RANGE);
    input.carrier_hz=-19900;
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    assert(!gnss_wire_validate(&f,&error)); /* reaches the limit within rounding tolerance */
    f.channel[0].value.code_delta=1846;
    assert(gnss_wire_validate(&f,&error)==GNSS_E_RANGE);
    assert(!gnss_numeric_quantize(&input,&f.channel[0].value,NULL));
    memset(bytes,0xa5,sizeof(bytes));length=9;
    assert(gnss_wire_encode(&f,bytes,20,&length,&error)==GNSS_E_CAPACITY && bytes[0]==0xa5 && length==9);
    puts("GPS wire layout, CRC, validation and atomicity passed");return 0;
}
