#include "e200_stats.h"

void e200_latency_add(struct e200_latency *lat,uint64_t ns)
{
    const uint64_t us=ns/1000+(ns%1000!=0);
    uint64_t bucket=us/1000+(us%1000!=0);
    if(bucket>E200_LAT_MS) bucket=E200_LAT_MS;
    ++lat->buckets[bucket];
    ++lat->count;
    if(us>lat->max_us) lat->max_us=us;
}

uint64_t e200_latency_p999_us(const struct e200_latency *lat)
{
    if(!lat->count) return 0;
    const uint64_t rank=lat->count-lat->count/1000;
    uint64_t sum=0;
    for(unsigned i=0;i<E200_LAT_MS;++i) {
        sum+=lat->buckets[i];
        if(sum>=rank) return (uint64_t)i*1000;
    }
    return lat->max_us;
}
