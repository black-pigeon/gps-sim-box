#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "scene_internal.h"
#include "navigation_internal.h"
int gnss_scene_symbol_events(const gnss_scene *s,unsigned ch,uint64_t first,uint64_t samples,
    gnss_symbol_event *events,size_t capacity,size_t *count,gnss_error *error)
{
    if(!s || !events || !count || ch>=s->info.channels || !samples || samples>10ULL*s->config.sample_rate_hz)
        return gnss_fail(error,GNSS_E_ARGUMENT,0,"Invalid symbol event request");
    if(first>=s->info.sample_count || samples>s->info.sample_count-first)
        return gnss_fail(error,GNSS_E_STALE,0,"Symbol request outside scene horizon");
    gnss_channel_epoch initial,last;int rc;
    if((rc=gnss_scene_channel_at(s,ch,first,&initial,error))
       || (rc=gnss_scene_channel_at(s,ch,first+samples-1,&last,error))) return rc;
    if(last.phase.bit_index<initial.phase.bit_index || last.phase.bit_index-initial.phase.bit_index>510)
        return gnss_fail(error,GNSS_E_RANGE,0,"Nonmonotone or excessive navigation progress");
    size_t needed=(size_t)(last.phase.bit_index-initial.phase.bit_index)+1;
    if(capacity<needed) return gnss_fail(error,GNSS_E_CAPACITY,0,"Symbol event buffer too small");
    gnss_symbol_event *tmp=malloc(needed*sizeof(*tmp));
    if(!tmp) return gnss_fail(error,GNSS_E_MEMORY,0,"Cannot allocate symbol events");
    tmp[0]=(gnss_symbol_event){first,initial.phase.bit_index,initial.phase.sign};
    double signal_start=gnss_time_delta(initial.range.signal_time,s->info.navigation_start[ch]);
    double signal_span=gnss_time_delta(last.range.signal_time,initial.range.signal_time);
    for(size_t k=1;k<needed;++k) {
        uint64_t target=initial.phase.bit_index+k,lo=tmp[k-1].sample+1,hi=first+samples-1;
        gnss_lnav_sample v;
        /* Estimate a small bracket from the two signal times. Only an exact
         * bit lookup can discard either side of a probe, as in binary search. */
        if(signal_span>0) {
            double offset=(target*0.020-signal_start)*(double)(samples-1)/signal_span;
            if(isfinite(offset) && offset>=0 && offset<=(double)(samples-1)) {
                uint64_t guess=first+(uint64_t)offset;
                uint64_t below=guess>=2?guess-2:0;
                uint64_t above=guess+2;
                if(below>=lo && below<hi) {
                    if((rc=gnss_scene_symbol_at(s,ch,below,&v,error))) goto fail;
                    if(v.bit_index<target) lo=below+1;
                    else hi=below;
                }
                if(above>=lo && above<hi) {
                    if((rc=gnss_scene_symbol_at(s,ch,above,&v,error))) goto fail;
                    if(v.bit_index<target) lo=above+1;
                    else hi=above;
                }
            }
        }
        while(lo<hi) {
            uint64_t mid=lo+(hi-lo)/2;
            if((rc=gnss_scene_symbol_at(s,ch,mid,&v,error))) goto fail;
            if(v.bit_index<target) lo=mid+1;else hi=mid;
        }
        if((rc=gnss_scene_symbol_at(s,ch,lo,&v,error))) goto fail;
        if(v.bit_index!=target) {rc=gnss_fail(error,GNSS_E_RANGE,0,"Skipped navigation boundary");goto fail;}
        tmp[k]=(gnss_symbol_event){lo,target,v.sign};
    }
    memcpy(events,tmp,needed*sizeof(*events));free(tmp);*count=needed;return gnss_fail(error,0,0,"");
fail:
    free(tmp);return rc;
}
