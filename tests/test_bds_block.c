#include <assert.h>
#include <math.h>
#include <string.h>
#include "gnss_bds_runs.h"

static const uint32_t fs = 7680000;
static const uint64_t code_period = UINT64_C(2046) << 32;

/* Independent receiver reference for the moving two-waypoint fixture. */
static gnss_bds_range expected_range(const gnss_bds_static_scene *scene, unsigned slot, uint64_t sample)
{
    double xyz[3];
    const double *rx = scene->receiver_m;
    const double seconds = (double)sample / fs;
    if (scene->path_points) {
        const gnss_scene_waypoint *a = &scene->path[0], *b = &scene->path[1];
        const double u = fmin(1, fmax(0, (seconds - a->time_s) / (b->time_s - a->time_s)));
        const double fraction = 6 * pow(u, 5) - 15 * pow(u, 4) + 10 * pow(u, 3);
        for (unsigned k = 0; k < 3; ++k)
            xyz[k] = a->position_m[k] + fraction * (b->position_m[k] - a->position_m[k]);
        rx = xyz;
    }
    gnss_bdt_time time = {scene->start.week, (scene->start.sow + sample / fs) + (double)(sample % fs) / fs};
    gnss_bds_range range;
    assert(gnss_bds_range_at(&scene->ephemerides[slot], time, rx, &range) == GNSS_OK);
    return range;
}

static void check_lane(const gnss_bds_static_scene *scene, const gnss_bds_iono *iono,
                       const gnss_bds_d1_pages *pages, const gnss_bds_b1i_block *block,
                       unsigned slot)
{
    const gnss_bds_b1i_lane *lane = &block->lanes[slot];
    const gnss_bds_ephemeris *eph = &scene->ephemerides[slot];
    const gnss_bds_range start = expected_range(scene, slot, block->first_sample);
    const gnss_bds_range end = expected_range(scene, slot, block->end_sample);
    double start_ms = start.signal_time.sow * 1000;
    double end_ms = end.signal_time.sow * 1000;
    uint64_t n = block->end_sample - block->first_sample;
    assert(lane->prn == eph->prn && lane->chip_q32 < code_period);
    double initial_chips = (double)lane->chip_q32 / 4294967296.0;
    double final_chips = (double)((lane->chip_q32 + n * lane->chip_step_q32) % code_period) / 4294967296.0;
    assert(fabs(remainder(initial_chips - (start_ms - floor(start_ms)) * 2046, 2046)) < .001);
    assert(fabs(remainder(final_chips - (end_ms - floor(end_ms)) * 2046, 2046)) < .001);
    double turns = -(end.pseudorange_m - start.pseudorange_m) * 1561098000.0 / 299792458.0;
    double advanced = (double)(uint32_t)(n * lane->carrier_step_q32) / 4294967296.0;
    assert(fabs(remainder(advanced - turns, 1)) < .0001);

    gnss_bds_nh_run runs[GNSS_BDS_B1I_BLOCK_RUNS];
    size_t count = 0;
    assert(gnss_bds_static_nh_runs(scene, slot, iono, pages, fs, block->first_sample, block->end_sample,
                                  runs, GNSS_BDS_B1I_BLOCK_RUNS, &count) == GNSS_OK);
    assert(count == lane->run_count && count > 90);
    for (size_t i = 0; i < count; ++i) {
        assert(lane->runs[i].first_sample == runs[i].first_sample);
        assert(lane->runs[i].end_sample == runs[i].end_sample);
        assert(lane->runs[i].negative == runs[i].negative);
        if (scene->path_points) {
            double a = expected_range(scene, slot, runs[i].first_sample).signal_time.sow * 1000;
            double b = expected_range(scene, slot, runs[i].end_sample - 1).signal_time.sow * 1000;
            assert(floor(a) == floor(b));
            if (i) {
                double prev = expected_range(scene, slot, runs[i].first_sample - 1).signal_time.sow * 1000;
                assert(floor(a) == floor(prev) + 1);
            }
        }
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const double rad = 0.017453292519943295;
    gnss_bds_rinex_table table = {0};
    assert(gnss_bds_rinex_read(argv[1], &table, NULL) == GNSS_OK && table.has_global_iono);
    const gnss_bds_static_config config = {{1090, 335429.999876544}, 31.2304 * rad,
                                           121.4737 * rad, 20, 5 * rad, 8};
    gnss_bds_static_scene scene;
    assert(gnss_bds_static_open(&table, &config, &scene) == GNSS_OK && scene.count == 8);
    const gnss_bds_d1_pages pages = {.almanac_epoch = {1090, 331776},
        .utc = {.present = true, .leap_before = 4, .leap_after = 4, .leap_week = 1090}};

    const uint64_t first = 897, cut = first + fs / 10, end = cut + fs / 10;
    gnss_bds_b1i_block a, b;
    assert(gnss_bds_b1i_build_block(&scene, &table.global_iono, &pages, first, cut, &a) == GNSS_OK);
    assert(gnss_bds_b1i_build_block(&scene, &table.global_iono, &pages, cut, end, &b) == GNSS_OK);
    assert(a.count == 8 && b.count == 8);
    assert(a.first_sample == first && a.end_sample == cut && b.first_sample == cut && b.end_sample == end);
    for (unsigned i = 0; i < a.count; ++i) {
        check_lane(&scene, &table.global_iono, &pages, &a, i);
        check_lane(&scene, &table.global_iono, &pages, &b, i);
        uint64_t code = (a.lanes[i].chip_q32 + (cut - first) * a.lanes[i].chip_step_q32) % code_period;
        uint32_t carrier = a.lanes[i].carrier_q32 + (uint32_t)((cut - first) * a.lanes[i].carrier_step_q32);
        assert(fabs(remainder(((double)code - (double)b.lanes[i].chip_q32) / 4294967296.0, 2046)) < .001);
        assert(fabs(remainder(((double)carrier - b.lanes[i].carrier_q32) / 4294967296.0, 1)) < .0001);
    }

    gnss_bds_static_scene moving = scene;
    moving.path_points = 2;
    moving.path[0].time_s = 45;
    moving.path[1].time_s = 295;
    memcpy(moving.path[0].position_m, scene.receiver_m, sizeof(scene.receiver_m));
    memcpy(moving.path[1].position_m, scene.receiver_m, sizeof(scene.receiver_m));
    moving.path[1].position_m[0] += 6000;
    const unsigned joins[] = {45, 170, 295};
    for (unsigned j = 0; j < sizeof(joins)/sizeof(*joins); ++j) {
        const uint64_t boundary = (uint64_t)joins[j] * fs;
        assert(gnss_bds_b1i_build_block(&moving, &table.global_iono, &pages, boundary - fs/10, boundary, &a) == GNSS_OK);
        assert(gnss_bds_b1i_build_block(&moving, &table.global_iono, &pages, boundary, boundary + fs/10, &b) == GNSS_OK);
        for (unsigned i = 0; i < a.count; ++i) {
            check_lane(&moving, &table.global_iono, &pages, &a, i);
            check_lane(&moving, &table.global_iono, &pages, &b, i);
            uint64_t code = (a.lanes[i].chip_q32 + (fs/10) * a.lanes[i].chip_step_q32) % code_period;
            uint32_t carrier = a.lanes[i].carrier_q32 + (uint32_t)((fs/10) * a.lanes[i].carrier_step_q32);
            assert(fabs(remainder(((double)code - (double)b.lanes[i].chip_q32) / 4294967296.0, 2046)) < .001);
            assert(fabs(remainder(((double)carrier - b.lanes[i].carrier_q32) / 4294967296.0, 1)) < .0001);
        }
    }

    unsigned char prior[sizeof b];
    memcpy(prior, &b, sizeof b);
    assert(gnss_bds_b1i_build_block(&scene, NULL, &pages, first, cut, &b) == GNSS_E_MISSING);
    assert(!memcmp(prior, &b, sizeof b));
    assert(gnss_bds_b1i_build_block(&scene, &table.global_iono, &pages, first, cut + 1, &b) == GNSS_E_RANGE);
    assert(!memcmp(prior, &b, sizeof b));
    scene.ephemerides[7].transmission.sow -= GNSS_BDS_REFERENCE_AGE_S;
    assert(gnss_bds_b1i_build_block(&scene, &table.global_iono, &pages, first, cut, &b) == GNSS_E_STALE);
    assert(!memcmp(prior, &b, sizeof b));
    gnss_bds_rinex_free(&table);
    return 0;
}
