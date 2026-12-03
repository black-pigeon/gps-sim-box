#ifndef GNSS_BDS_D1_H
#define GNSS_BDS_D1_H

#include "gnss_bds_rinex.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { GNSS_BDS_D1_INFO_BITS = 224, GNSS_BDS_D1_WIRE_BITS = 300,
       GNSS_BDS_D1_NH_SYMBOLS = 20 };

/* One byte per bit in transmit order. Buffers must not overlap. Output is
 * unchanged on error. Encoding operates on an already packed D1 subframe. */
int gnss_bds_d1_encode(const uint8_t *info, size_t count, uint8_t *bits, size_t capacity);

/* Encode SF1, SF2 and SF3 from one healthy MEO/IGSO ephemeris. start is the
 * SF1 start in BDT (a 30-second frame boundary); its week supplies WN.
 * iono must be explicitly available. The caller selects a current ephemeris
 * and ionosphere model. Output is unchanged on error. Does not emit SF4/5. */
int gnss_bds_d1_ephemeris(const gnss_bds_ephemeris *eph, const gnss_bds_iono *iono,
                         gnss_bdt_time start, uint8_t subframes[3][GNSS_BDS_D1_WIRE_BITS]);

typedef struct {
    bool present;
    double sqrt_a, ecc, m0, omega0, omega_dot, delta_i, omega, a0, a1;
} gnss_bds_d1_almanac;

typedef struct {
    bool present;
    double a0_s, a1_sps;
    int8_t leap_before, leap_after;
    int32_t leap_week;
    uint8_t leap_day;
} gnss_bds_d1_utc;

typedef struct {
    gnss_bdt_time almanac_epoch; /* Shared TOA/WNa, with TOA a multiple of 4096 seconds. */
    gnss_bds_d1_almanac almanac[63]; /* Index PRN - 1; angle terms are in radians. */
    uint16_t health[63]; /* ICD 9-bit Hea. Ignored where almanac is absent. */
    bool extended;
    gnss_bds_d1_utc utc;
} gnss_bds_d1_pages;

/* SF4/SF5 at the given 30-second frame start, using the BDT week boundary
 * as page 1 / extension group 1. Missing almanacs have zero sqrt(A) and
 * unavailable health (0x100); a missing UTC page returns GNSS_E_MISSING.
 * SF5 page 9 carries zero in the not-broadcast synchronization fields. */
int gnss_bds_d1_side_pages(const gnss_bds_d1_pages *pages, gnss_bdt_time start,
                          uint8_t subframes[2][GNSS_BDS_D1_WIRE_BITS]);
int gnss_bds_d1_frame(const gnss_bds_ephemeris *eph, const gnss_bds_iono *iono,
                      const gnss_bds_d1_pages *pages, gnss_bdt_time start,
                      uint8_t subframes[5][GNSS_BDS_D1_WIRE_BITS]);

/* Start at a navigation-bit boundary; each bit expands to 20 one-ms symbols.
 * This applies the NH overlay, not the B1I ranging code. */
int gnss_bds_d1_expand_nh(const uint8_t *bits, size_t count, uint8_t *symbols, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
