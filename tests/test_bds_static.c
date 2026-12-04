#include <assert.h>
#include <math.h>
#include <string.h>
#include "gnss_bds_orbit.h"
#include "gnss_bds_d1.h"

static const double c = 299792458.0;
static const double rad = 0.017453292519943295;
static const gnss_bdt_time epoch = {1090, 335400};

static void near(double actual, double expected, double tolerance)
{
    assert(fabs(actual - expected) <= tolerance);
}

static void check_c19(const gnss_bds_ephemeris *c19)
{
    /* Independent fixed-point Kepler solve and centered differences, using
     * the broadcast fields in the accompanying RINEX excerpt. */
    const double receiver[] = {-2850082.437527198, 4655707.465560253, 3287773.5255759475};
    const double pos[] = {-6424892.550869625, 14058793.178211702, 23248060.785343476};
    const double vel[] = {-2160.477673956193, -1534.277684353292, 333.48546513170004};
    gnss_bds_satellite_state state;
    assert(gnss_bds_satellite_state_at(c19, epoch, &state) == GNSS_OK);
    for (unsigned i = 0; i < 3; ++i) {
        near(state.position_m[i], pos[i], 0.0005);
        near(state.velocity_mps[i], vel[i], 0.00005);
    }
    near(state.clock_s, -0.0009425307617017512, 1e-15);
    near(state.clock_drift_sps, -2.542843648319082e-12, 1e-17);

    gnss_bds_range r;
    assert(gnss_bds_range_at(c19, epoch, receiver, &r) == GNSS_OK);
    near(r.geometric_m, 22351967.994944647, .0005);
    near(r.pseudorange_m, 22634531.60867899, .0005);
    near(r.doppler_hz, 11.012591882400558, .001);
    assert(r.transmit_time.week == epoch.week && r.signal_time.week == epoch.week);
    near((epoch.sow - r.transmit_time.sow) * c, r.geometric_m, .03);
    near((epoch.sow - r.signal_time.sow) * c, r.pseudorange_m, .04);

    gnss_bds_ephemeris toggled = *c19;
    toggled.tgd1 = 0;
    toggled.tgd2 = -c19->tgd2;
    gnss_bds_range no_group_delay;
    assert(gnss_bds_range_at(&toggled, epoch, receiver, &no_group_delay) == GNSS_OK);
    near(r.pseudorange_m - no_group_delay.pseudorange_m, c * c19->tgd1, 1e-8);
    toggled.toc = toggled.toe = (gnss_bdt_time){1090, 604792};
    assert(gnss_bds_range_at(&toggled, (gnss_bdt_time){1091, 0}, receiver, &r) == GNSS_OK);
    assert(r.transmit_time.week == 1090 && r.transmit_time.sow > 604799);
    assert(r.signal_time.week == 1090 && r.signal_time.sow > 604799);
    assert(gnss_bds_satellite_state_at(c19, (gnss_bdt_time){1091, epoch.sow}, &state) == GNSS_E_STALE);

    /* The last usable signal may arrive just after the satellite-age deadline. */
    gnss_bdt_time edge = c19->toe;
    edge.sow += GNSS_BDS_REFERENCE_AGE_S + .01;
    assert(gnss_bds_range_at(c19, edge, receiver, &r) == GNSS_OK);
    edge.sow += .3;
    assert(gnss_bds_range_at(c19, edge, receiver, &r) == GNSS_E_STALE);
}

static bool exclude_prn(const gnss_bds_static_scene *scene, const gnss_bds_ephemeris *eph, const void *excluded)
{
    (void)scene;
    return eph->prn != *(const uint8_t *)excluded;
}

static void check_scene(const gnss_bds_rinex_table *table)
{
    const gnss_bds_static_config config = {
        .start = epoch, .latitude_rad = 31.2304 * rad, .longitude_rad = 121.4737 * rad,
        .height_m = 20, .min_elevation_rad = 5 * rad, .max_channels = 12
    };
    gnss_bds_static_scene scene;
    assert(gnss_bds_static_open(table, &config, &scene) == GNSS_OK);
    gnss_bds_static_epoch snapshot;
    assert(gnss_bds_static_at(&scene, epoch, &snapshot) == GNSS_OK);
    static const struct { int prn; double elevation_deg, pseudorange_m, doppler_hz; } expected[] = {
        { 6, 59.993173106, 36509755.59519, 346.082885 },
        {19, 57.267383109, 22634531.60868, 11.012592 },
        {12, 49.795765878, 22577754.80886, -915.624988 },
        { 9, 47.944915630, 37423414.91317, 403.925267 },
        {35, 39.347247756, 23633523.50169, -1178.995453 },
        {20, 33.854536206, 24128043.16518, -1509.403832 },
        {29, 23.794674824, 24697322.71272, -2969.541236 },
        {31, 16.456802414, 25229926.59393, 1338.254648 }
    };
    assert(snapshot.count == sizeof(expected) / sizeof(expected[0]));
    for (unsigned i = 0; i < snapshot.count; ++i) {
        assert(snapshot.channels[i].prn == expected[i].prn);
        near(snapshot.channels[i].elevation_rad, expected[i].elevation_deg * rad, 1e-10);
        near(snapshot.channels[i].range.pseudorange_m, expected[i].pseudorange_m, .001);
        near(snapshot.channels[i].range.doppler_hz, expected[i].doppler_hz, .001);
    }

    /* Exercise the selected stars through the D1/NH chain at a point in SF1. */
    assert(table->has_global_iono);
    assert(gnss_bds_static_at(&scene, (gnss_bdt_time){1090, epoch.sow + 1}, &snapshot) == GNSS_OK);
    for (unsigned i = 0; i < snapshot.count; ++i) {
        gnss_bdt_time signal = snapshot.channels[i].range.signal_time;
        gnss_bdt_time sf1 = {signal.week, 30 * floor(signal.sow / 30)};
        assert(sf1.week == epoch.week && sf1.sow == epoch.sow);
        uint8_t wire[3][GNSS_BDS_D1_WIRE_BITS], nh[GNSS_BDS_D1_WIRE_BITS * GNSS_BDS_D1_NH_SYMBOLS];
        assert(gnss_bds_d1_ephemeris(&scene.ephemerides[i], &table->global_iono, sf1, wire) == GNSS_OK);
        assert(gnss_bds_d1_expand_nh(wire[0], sizeof(wire[0]), nh, sizeof(nh)) == GNSS_OK);
        unsigned slot = (unsigned)floor((signal.sow - sf1.sow) * 1000);
        assert(slot >= 850 && slot < 1000 && nh[slot] <= 1);
    }

    gnss_bds_static_epoch later;
    assert(gnss_bds_static_at(&scene, (gnss_bdt_time){1090, epoch.sow + 30}, &later) == GNSS_OK);
    for (unsigned i = 0; i < snapshot.count; ++i) {
        assert(later.channels[i].prn == snapshot.channels[i].prn);
        assert(later.channels[i].range.pseudorange_m != snapshot.channels[i].range.pseudorange_m);
    }
    unsigned char previous[sizeof(later)];
    memcpy(previous, &later, sizeof(later));
    assert(gnss_bds_static_at(&scene, (gnss_bdt_time){1090, epoch.sow + 7200}, &later) == GNSS_E_STALE);
    assert(!memcmp(previous, &later, sizeof(later)));

    gnss_bds_static_config capped = config;
    capped.max_channels = 4;
    const uint8_t rejected = scene.ephemerides[0].prn;
    gnss_bds_static_scene filtered;
    assert(gnss_bds_static_open_filtered(table, &capped, &filtered, exclude_prn, &rejected) == GNSS_OK);
    assert(filtered.count == 4);
    for (unsigned i = 0; i < filtered.count; ++i)
        assert(filtered.ephemerides[i].prn == scene.ephemerides[i + 1].prn);

    /* Duplicates: a newer known record wins, a future/unhealthy/missing one cannot evict it. */
    gnss_bds_ephemeris variants[5];
    for (unsigned i = 0; i < 5; ++i) variants[i] = scene.ephemerides[1];
    variants[1].transmission.sow = 335000;
    variants[2].transmission.sow = 335500;
    variants[3].transmission.sow = 335100;
    variants[3].sat_h1 = 1;
    variants[4].transmission.sow = 335200;
    variants[4].has_transmission_time = false;
    gnss_bds_rinex_table dupes = {.count = 5, .records = variants};
    assert(gnss_bds_static_open(&dupes, &config, &scene) == GNSS_OK);
    assert(scene.count == 1 && scene.ephemerides[0].transmission.sow == 335000);
    variants[1].transmission.sow = 335399.99; /* After the signal left the satellite. */
    assert(gnss_bds_static_open(&dupes, &config, &scene) == GNSS_OK);
    assert(scene.count == 1 && scene.ephemerides[0].transmission.sow == 334800);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    gnss_bds_rinex_table table = {0};
    assert(gnss_bds_rinex_read(argv[1], &table, NULL) == GNSS_OK);
    for (size_t i = 0; i < table.count; ++i) {
        if (table.records[i].prn != 19) continue;
        check_c19(&table.records[i]);
        check_scene(&table);
        gnss_bds_rinex_free(&table);
        return 0;
    }
    assert(!"C19 fixture missing");
    return 1;
}
