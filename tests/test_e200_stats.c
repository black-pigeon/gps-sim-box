#include <assert.h>
#include "e200_stats.h"

int main(void)
{
    struct e200_latency lat={0};
    assert(e200_latency_p999_us(&lat)==0);
    for(unsigned i=0;i<999;i++) e200_latency_add(&lat,1100000);
    e200_latency_add(&lat,20800123);
    assert(lat.count==1000 && lat.max_us==20801);
    assert(e200_latency_p999_us(&lat)==2000);
    e200_latency_add(&lat,1500000000);
    assert(lat.count==1001 && lat.max_us==1500000);
    assert(e200_latency_p999_us(&lat)==21000);
    struct e200_latency slow={0};
    e200_latency_add(&slow,1700000123);
    assert(e200_latency_p999_us(&slow)==1700001);
    return 0;
}
