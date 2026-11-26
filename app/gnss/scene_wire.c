#include <stdlib.h>
#include "gnss_scene_wire.h"
#include "scene_internal.h"
#include "navigation_internal.h"
static int event_order(const void *left,const void *right)
{
    const gnss_wire_event *a=left,*b=right;
    if(a->sample!=b->sample) return a->sample<b->sample?-1:1;
    return (int)a->slot-(int)b->slot;
}
int gnss_scene_wire_frame(const gnss_scene *s,const gnss_scene_wire_config *cfg,
    uint64_t first,uint64_t samples,gnss_wire_frame *out,gnss_error *error)
{
    if(!s || !cfg || !out || !cfg->generation || !samples)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid scene frame arguments");
    if(first>=s->info.sample_count || samples>s->info.sample_count-first)
        return gnss_fail(error,GNSS_E_STALE,0,"Frame outside scene horizon");
    uint32_t fs=s->config.sample_rate_hz;
    if(fs<4000000 || samples>fs/10 || cfg->sample_origin>UINT64_MAX-first-samples)
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid scene frame rate/window or sample origin");
    gnss_scene_epoch a,b;
    int rc=gnss_scene_epoch_at(s,first,&a,error);if(rc) return rc;
    rc=gnss_scene_epoch_at(s,first+samples-1,&b,error);if(rc) return rc;
    double elapsed=(double)(samples-1)/fs;
    gnss_wire_frame f={.kind=first?GNSS_FRAME_UPDATE:GNSS_FRAME_INIT,.sample_rate_hz=fs,
        .generation=cfg->generation,.channel_count=(uint16_t)a.channels,
        .apply_sample=cfg->sample_origin+first,.end_sample=cfg->sample_origin+first+samples};
    for(unsigned ch=0;ch<a.channels;++ch) {
        const gnss_channel_epoch *x=&a.channel[ch],*y=&b.channel[ch];
        gnss_numeric_input v={.sample_rate_hz=fs,.code_epoch=first?0:x->phase.code_epoch,
            .code_phase_chips=first?0:x->phase.code_phase_chips,.carrier_phase_cycles=first?0:x->carrier_phase_cycles,
            .code_hz=x->range.code_hz,.carrier_hz=x->range.doppler_hz,.amplitude=cfg->amplitudes[ch]};
        if(elapsed>0) {
            v.carrier_rate_hzps=(y->range.doppler_hz-x->range.doppler_hz)/elapsed;
            /* Derive code slope from carrier slope to avoid cancellation in
             * subtracting two approximately 1 MHz rates on short windows. */
            v.code_rate_hzps=v.carrier_rate_hzps/1540.;
        }
        f.channel[ch].slot=(uint8_t)ch;f.channel[ch].svid=(uint8_t)x->svid;
        rc=gnss_numeric_quantize(&v,&f.channel[ch].value,error);if(rc) return rc;
        gnss_symbol_event events[GNSS_WIRE_EVENTS/GNSS_WIRE_CHANNELS];size_t n=0;
        rc=gnss_scene_symbol_events(s,ch,first,samples,events,sizeof(events)/sizeof(*events),&n,error);if(rc) return rc;
        for(size_t k=0;k<n;++k) f.event[f.event_count++]=(gnss_wire_event){
            cfg->sample_origin+events[k].sample,(uint8_t)ch,events[k].sign};
    }
    qsort(f.event,f.event_count,sizeof(*f.event),event_order);
    rc=gnss_wire_validate(&f,error);if(rc) return rc;
    *out=f;return gnss_fail(error,0,0,"");
}
