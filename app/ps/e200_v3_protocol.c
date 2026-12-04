#include <stdio.h>
#include "e200_v3_protocol.h"

static unsigned status(uint32_t reply) {return (reply>>24)&15u;}

static int failure(gnss_error *error, int code, const char *where, uint32_t reply)
{
    if(error) {
        *error=(gnss_error){.code=code};
        snprintf(error->message,sizeof(error->message),"E200 %s: response 0x%08x",where,(unsigned)reply);
    }
    return code;
}

static int submit(void *opaque, const uint8_t *bytes, size_t size, int final,
                  unsigned max_channels, gnss_error *error)
{
    struct e200_transport *transport=opaque;
    gnss_wire_frame f;
    int rc=gnss_wire_decode(bytes,size,&f,error);
    if(rc) return rc;
    if(f.channel_count>max_channels || f.sample_rate_hz!=7680000 || f.event_count>8*f.channel_count)
        return failure(error,GNSS_E_RANGE,"invalid mailbox channel, sample rate or event count",0);
    unsigned events[GNSS_WIRE_CHANNELS]={0};
    for(unsigned i=0;i<f.channel_count;++i)
        if(f.channel[i].slot!=i) return failure(error,GNSS_E_RANGE,"mailbox requires dense slots starting at zero",0);
    for(unsigned i=0;i<f.event_count;++i)
        if(++events[f.event[i].slot]>8) return failure(error,GNSS_E_RANGE,"mailbox allows eight events per slot",0);
    return e200_a3_submit_raw(transport,bytes,size,final,error);
}

int e200_a3_submit_raw(struct e200_transport *transport, const uint8_t *bytes, size_t size, int final,
                       gnss_error *error)
{
    uint32_t reply;
    unsigned arg=(unsigned)size|(final?8192u:0u);
    int rc=transport->request(transport->context,E200_BEGIN,arg,0,&reply,error);
    if(rc) return rc;
    if(status(reply)==E200_FULL && !(reply&E200_COUNT_MASK)) return GNSS_E_CAPACITY;
    if(status(reply)!=E200_MORE || (reply&E200_COUNT_MASK))
        return failure(error,GNSS_E_FORMAT,"BEGIN rejected",reply);
    for(size_t i=0;i<size;i+=4) {
        uint32_t word=(uint32_t)bytes[i]|((uint32_t)bytes[i+1]<<8)|((uint32_t)bytes[i+2]<<16)|((uint32_t)bytes[i+3]<<24);
        rc=transport->request(transport->context,E200_WORD,0,word,&reply,error);
        if(rc) return rc;
        unsigned expect=i+4==size?E200_OK:E200_MORE;
        if(status(reply)!=expect || (reply&E200_COUNT_MASK)!=i+4)
            return failure(error,GNSS_E_FORMAT,"WORD rejected",reply);
    }
    return GNSS_OK;
}

int gnss_e200_v3_submit(void *opaque, const uint8_t *bytes, size_t size, int final, gnss_error *error)
{
    return submit(opaque,bytes,size,final,1,error);
}

int gnss_e200_v4_submit(void *opaque, const uint8_t *bytes, size_t size, int final, gnss_error *error)
{
    return submit(opaque,bytes,size,final,GNSS_WIRE_CHANNELS,error);
}
