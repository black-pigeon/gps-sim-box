#include <stdlib.h>
#include <string.h>
#include "gnss_queue.h"
#include "navigation_internal.h"
struct gnss_queue {
    uint64_t sample,tail_end;
    uint32_t generation,rate;
    unsigned state,head,count,admitted,event_index,sealed;
    int fault;
    uint16_t mask;
    uint8_t svid[GNSS_WIRE_CHANNELS];
    int8_t sign[GNSS_WIRE_CHANNELS];
    gnss_numeric value[GNSS_WIRE_CHANNELS];
    gnss_wire_frame active,pending[GNSS_QUEUE_DEPTH];
};
int gnss_queue_create(uint64_t first,gnss_queue **out,gnss_error *error)
{
    if(!out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing queue output");
    gnss_queue *q=calloc(1,sizeof(*q));
    if(!q) return gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate queue");
    q->sample=first;*out=q;return gnss_fail(error,0,0,"");
}
void gnss_queue_free(gnss_queue *q) {free(q);}
int gnss_queue_reset(gnss_queue *q,uint64_t first,gnss_error *error)
{
    if(!q) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing queue");
    memset(q,0,sizeof(*q));q->sample=first;return gnss_fail(error,0,0,"");
}
int gnss_queue_get_info(const gnss_queue *q,gnss_queue_info *out,gnss_error *error)
{
    if(!q || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing queue/info");
    *out=(gnss_queue_info){q->sample,q->generation,q->state,q->count,q->fault};
    return gnss_fail(error,0,0,"");
}
static int push(gnss_queue *q,const uint8_t *bytes,size_t length,int final,gnss_error *error)
{
    if(!q) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing queue");
    if(q->state==GNSS_QUEUE_FAULT) return gnss_fail(error,q->fault,0,"Queue fault requires reset");
    if(q->sealed) return gnss_fail(error,GNSS_E_STALE,0,"Final frame already admitted");
    gnss_wire_frame f;int rc=gnss_wire_decode(bytes,length,&f,error);if(rc) return rc;
    if(q->count==GNSS_QUEUE_DEPTH) return gnss_fail(error,GNSS_E_CAPACITY,0,"Parameter queue full");
    if(f.apply_sample<q->sample) return gnss_fail(error,GNSS_E_STALE,0,"Late parameter frame");
    if(!q->admitted) {
        if(f.kind!=GNSS_FRAME_INIT) return gnss_fail(error,GNSS_E_FORMAT,0,"First frame must be INIT");
    } else {
        if(f.kind!=GNSS_FRAME_UPDATE || f.generation!=q->generation || f.sample_rate_hz!=q->rate
           || f.apply_sample!=q->tail_end)
            return gnss_fail(error,GNSS_E_FORMAT,0,"Frame sequence/generation/rate mismatch");
        uint16_t mask=0;
        for(unsigned k=0;k<f.channel_count;++k) {
            unsigned slot=f.channel[k].slot;mask|=(uint16_t)(1u<<slot);
            if(q->svid[slot]!=f.channel[k].svid)
                return gnss_fail(error,GNSS_E_FORMAT,0,"UPDATE changed channel mapping");
        }
        if(mask!=q->mask) return gnss_fail(error,GNSS_E_FORMAT,0,"UPDATE changed channel mask");
    }
    /* Full decode and sequence validation precede publication. */
    q->pending[(q->head+q->count)%GNSS_QUEUE_DEPTH]=f;++q->count;
    if(!q->admitted) {
        q->generation=f.generation;q->rate=f.sample_rate_hz;
        for(unsigned k=0;k<f.channel_count;++k) {
            unsigned slot=f.channel[k].slot;q->mask|=(uint16_t)(1u<<slot);q->svid[slot]=f.channel[k].svid;
        }
        q->admitted=1;
    }
    q->tail_end=f.end_sample;q->sealed=(unsigned)final;
    return gnss_fail(error,0,0,"");
}
int gnss_queue_push(gnss_queue *q,const uint8_t *bytes,size_t length,gnss_error *error)
{
    return push(q,bytes,length,0,error);
}
int gnss_queue_push_final(gnss_queue *q,const uint8_t *bytes,size_t length,gnss_error *error)
{
    return push(q,bytes,length,1,error);
}
static int silence(gnss_queue *q,gnss_queue_sample *out,int fault,gnss_error *error)
{
    if(fault) {q->fault=fault;q->state=GNSS_QUEUE_FAULT;}
    *out=(gnss_queue_sample){.sample=q->sample,.generation=q->generation,.silent=1,.fault=q->fault};
    if(q->state!=GNSS_QUEUE_DONE && q->sample!=UINT64_MAX) ++q->sample;
    return gnss_fail(error,q->fault,0,q->fault?"Latched parameter/numeric fault":"");
}
int gnss_queue_tick(gnss_queue *q,gnss_queue_sample *out,gnss_error *error)
{
    if(!q || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing queue/sample");
    if(q->state==GNSS_QUEUE_FAULT) return silence(q,out,q->fault,error);
    int at_end=q->state==GNSS_QUEUE_RUNNING && q->sample==q->active.end_sample;
    if(q->state==GNSS_QUEUE_DONE || (at_end && !q->count && q->sealed)) {
        q->state=GNSS_QUEUE_DONE;
        return silence(q,out,0,error);
    }
    if(q->sample==UINT64_MAX) return silence(q,out,GNSS_E_RANGE,error);
    if(at_end || (q->state==GNSS_QUEUE_READY && q->count && q->sample==q->pending[q->head].apply_sample)) {
        if(!q->count) return silence(q,out,GNSS_E_STALE,error);
        q->active=q->pending[q->head];q->head=(q->head+1)%GNSS_QUEUE_DEPTH;--q->count;q->event_index=0;
        for(unsigned k=0;k<q->active.channel_count;++k) {
            gnss_wire_channel *c=&q->active.channel[k];
            if(q->active.kind==GNSS_FRAME_INIT) q->value[c->slot]=c->value;
            else {
                int rc=gnss_numeric_update(&q->value[c->slot],&c->value,error);
                if(rc) return silence(q,out,rc,error);
            }
        }
        q->state=GNSS_QUEUE_RUNNING;
    }
    if(q->state!=GNSS_QUEUE_RUNNING) return silence(q,out,0,error);
    while(q->event_index<q->active.event_count && q->active.event[q->event_index].sample==q->sample) {
        const gnss_wire_event *v=&q->active.event[q->event_index++];q->sign[v->slot]=v->sign;
    }
    gnss_numeric next[GNSS_WIRE_CHANNELS];memcpy(next,q->value,sizeof(next));
    for(unsigned slot=0;slot<GNSS_WIRE_CHANNELS;++slot) if(q->mask&(1u<<slot)) {
        int rc=gnss_numeric_tick(&next[slot],error);if(rc) return silence(q,out,rc,error);
    }
    gnss_queue_sample result={.sample=q->sample,.generation=q->generation,.mask=q->mask};
    memcpy(result.svid,q->svid,sizeof(q->svid));memcpy(result.sign,q->sign,sizeof(q->sign));
    memcpy(result.channel,q->value,sizeof(q->value));
    memcpy(q->value,next,sizeof(next));++q->sample;*out=result;
    return gnss_fail(error,0,0,"");
}
