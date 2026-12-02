#include <math.h>
#include <stdlib.h>
#include "gnss_ps_stream.h"
#include "gnss_queue.h"
#include "navigation_internal.h"
#include "scene_internal.h"

struct gnss_ps_stream {
    const gnss_scene *scene;
    gnss_ps_stream_config config;
    uint64_t next,frames;
    uint8_t bytes[GNSS_WIRE_MAX_BYTES];
    size_t cached_length;
    gnss_ps_observer_fn observer;
    void *observer_context;
};

int gnss_ps_stream_open(const gnss_scene *scene,const gnss_ps_stream_config *cfg,
    gnss_ps_stream **out,gnss_error *error)
{
    if(!scene || !cfg || !out)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing PS scene, config or output");
    if(!cfg->wire.generation || !cfg->frame_samples || scene->config.sample_rate_hz<4000000
       || cfg->frame_samples>scene->config.sample_rate_hz/10 || cfg->low_water>=cfg->high_water
       || cfg->high_water>GNSS_QUEUE_DEPTH || cfg->wire.sample_origin>UINT64_MAX-scene->info.sample_count)
        return gnss_fail(error,GNSS_E_RANGE,0,"Invalid PS stream window, origin or watermarks");
    for(unsigned ch=0;ch<scene->info.channels;++ch) {
        double amp=cfg->wire.amplitudes[ch];
        if(!isfinite(amp) || amp<0 || amp>32767./32768.)
            return gnss_fail(error,GNSS_E_RANGE,0,"Invalid PS channel amplitude");
    }
    gnss_ps_stream *s=calloc(1,sizeof(*s));
    if(!s) return gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate PS stream");
    s->scene=scene;s->config=*cfg;
    *out=s;
    return gnss_fail(error,0,0,"");
}

void gnss_ps_stream_free(gnss_ps_stream *s) {free(s);}

void gnss_ps_stream_set_observer(gnss_ps_stream *s,gnss_ps_observer_fn observer,void *context)
{
    if(s) {s->observer=observer;s->observer_context=context;}
}

static void observe(gnss_ps_stream *s,gnss_ps_stage stage,int status)
{
    if(s->observer) s->observer(s->observer_context,stage,status);
}

int gnss_ps_stream_get_info(const gnss_ps_stream *s,gnss_ps_stream_info *out,gnss_error *error)
{
    if(!s || !out) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing PS stream or status output");
    *out=(gnss_ps_stream_info){s->config.wire.sample_origin+s->next,
        s->config.wire.sample_origin+s->scene->info.sample_count,s->frames};
    return gnss_fail(error,0,0,"");
}

int gnss_ps_stream_service(gnss_ps_stream *s,unsigned pending,gnss_ps_submit_fn submit,
    void *context,gnss_error *error)
{
    if(!s || !submit) return gnss_fail(error,GNSS_E_ARGUMENT,0,"Missing PS stream or submit callback");
    if(pending>GNSS_QUEUE_DEPTH) return gnss_fail(error,GNSS_E_RANGE,0,"Invalid pending frame count");
    if(pending>s->config.low_water) return gnss_fail(error,0,0,"");
    uint64_t total=s->scene->info.sample_count;
    for(;pending<s->config.high_water && s->next<total;++pending) {
        uint64_t count=total-s->next;
        if(count>s->config.frame_samples) count=s->config.frame_samples;
        int rc;
        if(!s->cached_length) {
            gnss_wire_frame frame;
            observe(s,GNSS_PS_GENERATE,0);
            rc=gnss_scene_wire_frame(s->scene,&s->config.wire,s->next,count,&frame,error);
            if(rc) {observe(s,GNSS_PS_FRAME_RESULT,rc);return rc;}
            observe(s,GNSS_PS_ENCODE,0);
            rc=gnss_wire_encode(&frame,s->bytes,sizeof(s->bytes),&s->cached_length,error);
            if(rc) {observe(s,GNSS_PS_FRAME_RESULT,rc);return rc;}
        }
        observe(s,GNSS_PS_SUBMIT,0);
        rc=submit(context,s->bytes,s->cached_length,!s->scene->config.continuous && count==total-s->next,error);
        observe(s,GNSS_PS_FRAME_RESULT,rc);
        if(rc) return rc;
        s->cached_length=0;s->next+=count;++s->frames;
    }
    return gnss_fail(error,0,0,"");
}
