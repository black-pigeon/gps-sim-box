#ifndef GNSS_E200_AB_PROFILE_H
#define GNSS_E200_AB_PROFILE_H
#include <math.h>
#include <string.h>

/* A common 8-lane anchor; fixed total assumes independently summed signals. */
static inline double e200_ab_gain(const char *mode, unsigned channels)
{
    if (!mode || (channels != 8 && channels != 10 && channels != 12)) return 0;
    if (!strcmp(mode, "per-star")) return .04;
    if (!strcmp(mode, "total")) return .04 * sqrt(8.0 / channels);
    return 0;
}
#endif
