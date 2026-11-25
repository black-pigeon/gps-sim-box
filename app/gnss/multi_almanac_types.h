/* SPDX-License-Identifier: MIT
 * File-local subset of multi-sdr-gps-sim/almanac.h, Copyright (c) 2026 Mictronics.
 * Full MIT text: reference/multi-sdr-gps-sim-core/LICENSE.
 * Preserves the original structure declarations; intentionally omits the
 * unrelated curl include and file/download declarations. No ABI crosses TUs.
 */
#ifndef ALMANAC_H
#define ALMANAC_H
#include "../../reference/multi-sdr-gps-sim-core/gps.h"
typedef struct {
    unsigned char health;
    unsigned short svid;
    unsigned int valid;
    double e,delta_i,omegadot,sqrta,omega0,aop,m0,af0,af1;
    gpstime_t toa;
} almanac_prn_t;
typedef struct {
    unsigned int valid;
    almanac_prn_t sv[MAX_SAT];
} almanac_gps_t;
#endif
