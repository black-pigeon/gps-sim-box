#include <math.h>
#include <string.h>
#include "gnss_bds_runs.h"
#include "bds_time_internal.h"
#include "track_motion.h"

enum { MS_PER_WEEK = GNSS_BDT_WEEK_SECONDS * 1000, MS_PER_FRAME = 30000,
       MS_PER_SUBFRAME = 6000, MAX_RUNS = GNSS_BDS_B1I_BLOCK_RUNS };

/* The callers bound sample to approximately two hours from start. */
static int sample_time(gnss_bdt_time start, uint32_t rate, uint64_t sample, gnss_bdt_time *out)
{
    double sow = (start.sow + (double)(sample / rate)) + (double)(sample % rate) / rate;
    int64_t week = start.week;
    if (sow >= GNSS_BDT_WEEK_SECONDS) {
        sow -= GNSS_BDT_WEEK_SECONDS;
        ++week;
    }
    if (week > INT32_MAX) return GNSS_E_RANGE;
    *out = (gnss_bdt_time){(int32_t)week, sow};
    return GNSS_OK;
}

static int signal_ms(const gnss_bds_static_scene *s, unsigned channel, uint32_t rate,
                     uint64_t sample, uint64_t *ms, double *fraction)
{
    gnss_bdt_time time;
    int rc = sample_time(s->start, rate, sample, &time);
    if (rc) return rc;
    const gnss_bds_ephemeris *eph = &s->ephemerides[channel];
    gnss_bds_range range;
    double xyz[3];
    const double *rx = s->receiver_m;
    if (s->path_points) {
        gnss_track_at(s->path, s->path_points, bdt_delta(time, s->start), xyz, NULL);
        rx = xyz;
    }
    rc = gnss_bds_range_at(eph, time, rx, &range);
    if (rc) return rc;
    if (bdt_delta(range.transmit_time, eph->transmission) > GNSS_BDS_REFERENCE_AGE_S) return GNSS_E_STALE;
    double value = range.signal_time.sow * 1000;
    double whole = floor(value);
    *ms = (uint64_t)range.signal_time.week * MS_PER_WEEK + (uint64_t)whole;
    if (fraction) *fraction = value - whole;
    return GNSS_OK;
}

int gnss_bds_static_nh_runs(const gnss_bds_static_scene *s, unsigned channel,
                            const gnss_bds_iono *iono, const gnss_bds_d1_pages *pages,
                            uint32_t rate, uint64_t first, uint64_t end,
                            gnss_bds_nh_run *out, size_t capacity, size_t *count)
{
    if (!s || !out || !count || !pages) return GNSS_E_ARGUMENT;
    if (!iono) return GNSS_E_MISSING;
    if (!bdt_valid(s->start) || channel >= s->count || s->count > GNSS_BDS_STATIC_MAX_CHANNELS
        || s->path_points > GNSS_SCENE_MAX_WAYPOINTS || s->path_points == 1
        || rate < 1000 || rate > 100000000 || end <= first || end - first > rate / 10
        || end > (uint64_t)(GNSS_BDS_REFERENCE_AGE_S + 1) * rate) return GNSS_E_RANGE;

    uint64_t ms, last_ms;
    double first_fraction, last_fraction;
    int rc = signal_ms(s, channel, rate, first, &ms, &first_fraction);
    if (!rc) rc = signal_ms(s, channel, rate, end - 1, &last_ms, &last_fraction);
    if (rc) return rc;
    if (last_ms < ms || last_ms - ms >= MAX_RUNS) return GNSS_E_RANGE;
    const uint64_t initial_sample = first, initial_ms = ms;
    const double span_ms = (double)(last_ms - ms) + last_fraction - first_fraction;
    const double samples_per_ms = span_ms > 0 ? (double)(end - 1 - first) / span_ms : 0;

    gnss_bds_nh_run result[MAX_RUNS];
    uint8_t wire[5][GNSS_BDS_D1_WIRE_BITS];
    uint64_t cached = UINT64_MAX;
    size_t n = 0;
    while (first < end) {
        unsigned in_frame = (unsigned)(ms % MS_PER_FRAME);
        uint64_t frame_ms = ms - in_frame;
        if (cached != frame_ms) {
            gnss_bdt_time start = {(int32_t)(frame_ms / MS_PER_WEEK), (double)(frame_ms % MS_PER_WEEK) / 1000};
            rc = gnss_bds_d1_frame(&s->ephemerides[channel], iono, pages, start, wire);
            if (rc) return rc;
            cached = frame_ms;
        }
        uint8_t nh[GNSS_BDS_D1_NH_SYMBOLS];
        rc = gnss_bds_d1_expand_nh(&wire[in_frame / MS_PER_SUBFRAME][(in_frame % MS_PER_SUBFRAME) / 20],
                                  1, nh, sizeof(nh));
        if (rc) return rc;
        uint64_t next = end, next_ms = last_ms;
        if (ms < last_ms) {
            uint64_t lo = first + 1, hi = end - 1;
            /* Interpolation only predicts the boundary. Confirm both sides
             * with the orbit model before narrowing the exact search. */
            double estimate = ((double)(ms - initial_ms + 1) - first_fraction) * samples_per_ms;
            if (estimate >= 0 && estimate <= (double)(end - 1 - initial_sample)) {
                uint64_t guess = initial_sample + (uint64_t)ceil(estimate), at;
                if (guess >= lo && guess <= hi) {
                    rc = signal_ms(s, channel, rate, guess, &at, NULL);
                    if (rc) return rc;
                    if (at > ms) {
                        hi = guess;
                        if (guess > lo) {
                            rc = signal_ms(s, channel, rate, guess - 1, &at, NULL);
                            if (rc) return rc;
                            if (at <= ms) lo = guess;
                            else hi = guess - 1;
                        }
                    } else {
                        lo = guess + 1;
                        if (lo < hi) {
                            rc = signal_ms(s, channel, rate, lo, &at, NULL);
                            if (rc) return rc;
                            if (at > ms) hi = lo;
                            else ++lo;
                        }
                    }
                }
            }
            while (lo < hi) {
                uint64_t mid = lo + (hi - lo) / 2, mid_ms;
                rc = signal_ms(s, channel, rate, mid, &mid_ms, NULL);
                if (rc) return rc;
                if (mid_ms <= ms) lo = mid + 1;
                else hi = mid;
            }
            next = lo;
            rc = signal_ms(s, channel, rate, next, &next_ms, NULL);
            if (rc) return rc;
            if (next_ms <= ms || next_ms > last_ms) return GNSS_E_RANGE;
        }
        if (n == capacity || n == MAX_RUNS) return GNSS_E_CAPACITY;
        result[n++] = (gnss_bds_nh_run){first, next, nh[in_frame % GNSS_BDS_D1_NH_SYMBOLS]};
        first = next;
        ms = next_ms;
    }
    memcpy(out, result, n * sizeof(*result));
    *count = n;
    return GNSS_OK;
}

int gnss_bds_b1i_build_block(const gnss_bds_static_scene *scene, const gnss_bds_iono *iono,
                            const gnss_bds_d1_pages *pages, uint64_t first, uint64_t end,
                            gnss_bds_b1i_block *out)
{
    const uint32_t rate = GNSS_BDS_B1I_BLOCK_RATE;
    if (!scene || !pages || !out) return GNSS_E_ARGUMENT;
    if (!iono) return GNSS_E_MISSING;
    if (!bdt_valid(scene->start) || end <= first || end - first > rate / 10
        || end > (uint64_t)(GNSS_BDS_REFERENCE_AGE_S + 1) * rate) return GNSS_E_RANGE;

    gnss_bdt_time t0, t1;
    gnss_bds_static_epoch a, b;
    int rc = sample_time(scene->start, rate, first, &t0);
    if (!rc) rc = sample_time(scene->start, rate, end, &t1);
    if (!rc) rc = gnss_bds_static_at(scene, t0, &a);
    if (!rc) rc = gnss_bds_static_at(scene, t1, &b);
    if (rc) return rc;

    const uint64_t code_period = UINT64_C(2046) << 32;
    const double c = 299792458.0, scale = 4294967296.0;
    const double samples = (double)(end - first);
    const double t0_ms = (scene->start.sow - floor(scene->start.sow)) * 1000
        + (double)(first % (rate / 1000)) / (rate / 1000);
    gnss_bds_b1i_block next = {.first_sample = first, .end_sample = end, .count = a.count};
    for (unsigned i = 0; i < a.count; ++i) {
        const double range = a.channels[i].range.pseudorange_m;
        const double delay_delta = (b.channels[i].range.pseudorange_m - range) / c;
        const double chip_step = (samples / rate - delay_delta) * 2046000 * scale / samples;
        const double carrier_step = -delay_delta * GNSS_BDS_B1I_CARRIER_HZ * scale / samples;
        if (!(chip_step >= 0.5 && chip_step < (double)code_period - 0.5)
            || !(fabs(carrier_step) < 2147483647.5)) return GNSS_E_RANGE;

        /* Avoid subtracting large BDT epochs to recover fractional code phase. */
        const double signal_ms = t0_ms - range / c * 1000;
        const double turns = -range / c * GNSS_BDS_B1I_CARRIER_HZ;
        gnss_bds_b1i_lane *lane = &next.lanes[i];
        lane->prn = a.channels[i].prn;
        lane->chip_q32 = (uint64_t)llround((signal_ms - floor(signal_ms)) * (double)code_period) % code_period;
        lane->chip_step_q32 = (uint64_t)llround(chip_step);
        lane->carrier_q32 = (uint32_t)llround((turns - floor(turns)) * scale);
        lane->carrier_step_q32 = (uint32_t)llround(carrier_step);
        size_t count;
        rc = gnss_bds_static_nh_runs(scene, i, iono, pages, rate, first, end, lane->runs, MAX_RUNS, &count);
        if (rc) return rc;
        lane->run_count = (uint8_t)count;
    }
    *out = next;
    return GNSS_OK;
}
