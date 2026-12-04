#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gnss_bds_runs.h"

static const uint32_t fs = 7680000;

static uint8_t expected(const gnss_bds_static_scene *s, unsigned channel, uint64_t sample,
                        const gnss_bds_iono *iono, const gnss_bds_d1_pages *pages)
{
    gnss_bds_range range;
    gnss_bdt_time receive = {s->start.week, s->start.sow + (double)sample / fs};
    assert(gnss_bds_range_at(&s->ephemerides[channel], receive, s->receiver_m, &range) == GNSS_OK);
    gnss_bdt_time frame = {range.signal_time.week, floor(range.signal_time.sow / 30) * 30};
    uint8_t wire[5][GNSS_BDS_D1_WIRE_BITS];
    assert(gnss_bds_d1_frame(&s->ephemerides[channel], iono, pages, frame, wire) == GNSS_OK);
    unsigned ms = (unsigned)floor((range.signal_time.sow - frame.sow) * 1000);
    static const char nh[] = "00000100110101001110";
    return wire[ms / 6000][(ms % 6000) / 20] ^ (uint8_t)(nh[ms % 20] - '0');
}

static void check_window(const gnss_bds_static_scene *s, unsigned channel, const gnss_bds_iono *iono,
                         const gnss_bds_d1_pages *pages, uint64_t first, uint64_t end, bool emit)
{
    gnss_bds_nh_run all[32], a[32], b[32];
    size_t n, na, nb;
    uint64_t cut = first + 9751;
    assert(gnss_bds_static_nh_runs(s, channel, iono, pages, fs, first, end, all, 32, &n) == GNSS_OK);
    assert(gnss_bds_static_nh_runs(s, channel, iono, pages, fs, first, cut, a, 32, &na) == GNSS_OK);
    assert(gnss_bds_static_nh_runs(s, channel, iono, pages, fs, cut, end, b, 32, &nb) == GNSS_OK);
    assert(n >= 7 && n <= 10 && all[0].first_sample == first && all[n - 1].end_sample == end);
    for (size_t k = 0; k < n; ++k) {
        if (k) assert(all[k].first_sample == all[k - 1].end_sample);
        if (k && k + 1 < n) {
            uint64_t len = all[k].end_sample - all[k].first_sample;
            assert(len >= 7679 && len <= 7681);
        }
        assert(all[k].negative == expected(s, channel, all[k].first_sample, iono, pages));
        assert(all[k].negative == expected(s, channel, all[k].end_sample - 1, iono, pages));
    }
    size_t k = 0;
    for (size_t i = 0; i < na + nb; ++i) {
        gnss_bds_nh_run r = i < na ? a[i] : b[i - na];
        assert(r.first_sample >= all[k].first_sample && r.end_sample <= all[k].end_sample);
        assert(r.negative == all[k].negative);
        if (emit) printf("%016llx %016llx %x\n", (unsigned long long)r.first_sample,
                         (unsigned long long)r.end_sample, r.negative);
        k += r.end_sample == all[k].end_sample;
    }
    assert(k == n);
    size_t count = 555;
    unsigned char prior[sizeof(a)];
    memcpy(prior, a, sizeof(a));
    assert(gnss_bds_static_nh_runs(s, channel, iono, pages, fs, first, end, a, 1, &count) == GNSS_E_CAPACITY);
    assert(count == 555 && !memcmp(prior, a, sizeof(a)));
}

int main(int argc, char **argv)
{
    assert(argc == 2 || (argc == 3 && !strcmp(argv[2], "--emit")));
    gnss_bds_rinex_table table = {0};
    assert(gnss_bds_rinex_read(argv[1], &table, NULL) == GNSS_OK && table.has_global_iono);
    const double rad = 0.017453292519943295;
    const gnss_bds_static_config cfg = {.start = {1090, 335400}, .latitude_rad = 31.2304 * rad,
        .longitude_rad = 121.4737 * rad, .height_m = 20, .min_elevation_rad = 5 * rad, .max_channels = 8};
    gnss_bds_static_scene s;
    assert(gnss_bds_static_open(&table, &cfg, &s) == GNSS_OK && s.ephemerides[1].prn == 19);
    /* Explicit, synthetic UTC fixture; not inferred from the RINEX header. */
    gnss_bds_d1_pages pages = {.almanac_epoch = {1090, 331776},
        .utc = {.present = true, .leap_before = 4, .leap_after = 4, .leap_week = 1090}};
    uint64_t first = UINT64_C(24) * fs + 545000;
    check_window(&s, 1, &table.global_iono, &pages, first, first + 55000, argc == 3); /* SF4 to SF5. */
    if (argc == 2) {
        first = UINT64_C(30) * fs + 545000;
        check_window(&s, 1, &table.global_iono, &pages, first, first + 55000, false); /* SF5 to SF1. */
    }
    gnss_bds_rinex_free(&table);
    return 0;
}
