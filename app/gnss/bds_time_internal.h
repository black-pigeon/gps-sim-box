#ifndef GNSS_BDS_TIME_INTERNAL_H
#define GNSS_BDS_TIME_INTERNAL_H

#include "gnss_bds_rinex.h"

static inline bool bdt_valid(gnss_bdt_time time)
{
    return time.week >= 0 && time.sow >= 0 && time.sow < GNSS_BDT_WEEK_SECONDS;
}

static inline double bdt_delta(gnss_bdt_time a, gnss_bdt_time b)
{
    return ((double)a.week - b.week) * GNSS_BDT_WEEK_SECONDS + (a.sow - b.sow);
}

#endif
