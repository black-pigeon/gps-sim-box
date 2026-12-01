#ifndef GNSS_E200_STATS_H
#define GNSS_E200_STATS_H
#include <stdint.h>

enum { E200_LAT_MS=1000 };
struct e200_latency {
    uint64_t count,max_us;
    uint32_t buckets[E200_LAT_MS+1];
};

void e200_latency_add(struct e200_latency *lat,uint64_t ns);
/* Nearest rank p99.9, bounded above by the 1 ms bucket edge (or the maximum
 * measured value for the overflow bucket). Zero means no samples or 0 ns. */
uint64_t e200_latency_p999_us(const struct e200_latency *lat);
#endif
