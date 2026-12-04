#ifndef GNSS_BDS_RINEX_H
#define GNSS_BDS_RINEX_H

#include <stdbool.h>
#include "gnss_navigation.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { GNSS_BDT_WEEK_SECONDS = 604800 };

/* Continuous BDT week since 2006-01-01, with 0 <= sow < 604800. */
typedef struct { int32_t week; double sow; } gnss_bdt_time;
typedef struct { double alpha[4], beta[4]; } gnss_bds_iono;

typedef struct {
    uint8_t prn, sat_h1, aode, aodc;
    gnss_bdt_time toc, toe, transmission;
    bool has_transmission_time;
    double af0, af1, af2;
    double sqrt_a, ecc, m0, delta_n, omega0, omega_dot, i0, idot, omega;
    double cuc, cus, crc, crs, cic, cis;
    double accuracy_m, tgd1, tgd2;
} gnss_bds_ephemeris;

typedef struct {
    double version;
    size_t count;
    gnss_bds_ephemeris *records;
    /* Only a complete untagged alpha/beta pair. Tagged corrections are not
     * interchangeable with the global fallback; this reader does not select them. */
    bool has_global_iono;
    gnss_bds_iono global_iono;
    /* Optional, usable only when the respective flag is set. Leap values
     * and event epoch are normalized to BDT, including in mixed files. */
    bool has_utc_correction, has_leap_event;
    gnss_bdt_time utc_reference;
    double utc_a0_s, utc_a1_sps;
    int leap_before, leap_after, leap_week, leap_day;
} gnss_bds_rinex_table;

/* RINEX 3.00-3.05 BeiDou or mixed navigation file. Angles remain in radians,
 * times in BDT seconds. All BeiDou records are retained in file order.
 * On success the caller owns records; on error out is unchanged. */
int gnss_bds_rinex_read(const char *path, gnss_bds_rinex_table *out, gnss_error *error);
void gnss_bds_rinex_free(gnss_bds_rinex_table *table);

/* B1I ICD v3 Table 4-1 PRN classes and SatH1, not an age or visibility check. */
bool gnss_bds_d1_eligible(const gnss_bds_ephemeris *eph);

#ifdef __cplusplus
}
#endif
#endif
