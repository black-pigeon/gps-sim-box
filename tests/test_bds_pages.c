#include <assert.h>
#include <math.h>
#include <string.h>
#include "gnss_bds_d1.h"

static uint32_t field(const uint8_t *wire, unsigned start, unsigned width)
{
    uint32_t value = 0;
    for (unsigned i = start; i < start + width; ++i) {
        unsigned index = i;
        if (i >= 26) {
            unsigned k = (i - 26) % 22;
            index = 30 + ((i - 26) / 22) * 30 + (k % 11) * 2 + k / 11;
        }
        value = (value << 1) | wire[index];
    }
    return value;
}

int main(void)
{
    static const double pi = 3.14159265358979323846;
    gnss_bds_d1_pages pages = {.almanac_epoch = {1025, 4096 * 81}, .extended = true,
        .utc = {.present = true, .a0_s = ldexp(-5, -30), .a1_sps = ldexp(13, -50),
                .leap_before = 4, .leap_after = 5, .leap_week = 1026, .leap_day = 3}};
    const gnss_bds_d1_almanac orbit = {.present = true, .sqrt_a = 5282.25,
        .ecc = ldexp(31, -21), .a1 = ldexp(17, -38), .a0 = ldexp(-11, -20),
        .omega0 = ldexp(3 * pi, -23), .delta_i = ldexp(-7 * pi, -19),
        .omega_dot = ldexp(9 * pi, -38), .omega = ldexp(-18 * pi, -23), .m0 = ldexp(99 * pi, -23)};
    pages.almanac[0] = pages.almanac[5] = pages.almanac[18] = pages.almanac[19] = orbit;
    pages.almanac[24] = pages.almanac[30] = pages.almanac[43] = pages.almanac[56] = orbit;
    pages.health[18] = 0x42; pages.health[19] = 0x82; pages.health[56] = 0x100;
    uint8_t sf[2][GNSS_BDS_D1_WIRE_BITS];
    for (unsigned n = 0; n < 144; ++n) {
        assert(gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, n * 30}, sf) == GNSS_OK);
        assert(field(sf[0], 15, 3) == 4 && field(sf[1], 15, 3) == 5);
        assert(field(sf[0], 18, 20) == n * 30 + 18 && field(sf[1], 18, 20) == n * 30 + 24);
        assert(field(sf[0], 39, 7) == n % 24 + 1 && field(sf[1], 39, 7) == n % 24 + 1);
    }
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 0}, sf));
    assert(field(sf[0], 46, 24) == 10818048 && field(sf[1], 46, 24) == 10818048);
    assert(field(sf[0], 70, 11) == 17 && field(sf[0], 81, 11) == 2037);
    assert(field(sf[0], 92, 24) == 3 && field(sf[0], 116, 17) == 31);
    assert(field(sf[0], 133, 16) == 65529 && field(sf[0], 149, 8) == 81);
    assert(field(sf[0], 157, 17) == 9 && field(sf[0], 174, 24) == 16777198);
    assert(field(sf[0], 198, 24) == 99 && field(sf[0], 222, 2) == 3);
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 180}, sf));
    assert(field(sf[0], 46, 24) == 0);
    assert(field(sf[1], 55, 9) == 0x100 && field(sf[1], 208, 9) == 0x42);
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 210}, sf));
    assert(field(sf[1], 46, 9) == 0x82 && field(sf[1], 145, 8) == 1 && field(sf[1], 153, 8) == 81);
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 240}, sf));
    for (unsigned i = 46; i < 224; ++i) assert(field(sf[1], i, 1) == 0);
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 270}, sf));
    assert(field(sf[1], 46, 8) == 4 && field(sf[1], 54, 8) == 5 && field(sf[1], 62, 8) == 2);
    assert(field(sf[1], 70, 32) == UINT32_MAX - 4 && field(sf[1], 102, 24) == 13 && field(sf[1], 126, 8) == 3);
    for (unsigned group = 0; group < 3; ++group) {
        assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 300 + group * 720}, sf));
        assert(field(sf[1], 46, 24) == 10818048 && field(sf[1], 222, 2) == group + 1);
        assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 690 + group * 720}, sf));
        assert(field(sf[1], 163, 2) == group + 1);
    }
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 1950}, sf));
    assert(field(sf[1], 222, 2) == 0); /* Group 3 page 18 is reserved. */
    pages.extended = false;
    assert(!gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 300}, sf));
    assert(field(sf[0], 222, 2) == 0 && field(sf[1], 46, 24) == 0 && field(sf[1], 222, 2) == 0);
    unsigned char before[sizeof(sf)];
    memcpy(before, sf, sizeof(sf));
    pages.utc.present = false;
    assert(gnss_bds_d1_side_pages(&pages, (gnss_bdt_time){1025, 270}, sf) == GNSS_E_MISSING);
    assert(!memcmp(before, sf, sizeof(sf)));
    return 0;
}
