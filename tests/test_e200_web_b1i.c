#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include "tx-b1i.h"

static void upload(bool utc)
{
    FILE *in = fopen(E200_TX_B1I_PRESET_FILE, "r");
    const char *temp = E200_TX_NAV_DIR "/test-upload.tmp";
    FILE *out = fopen(temp, "w");
    assert(in && out);
    char line[256];
    while (fgets(line, sizeof(line), in)) {
        if (utc && strlen(line) >= 73 && !strncmp(line + 60, "END OF HEADER", 13)) {
            assert(fprintf(out, "%-60sTIME SYSTEM CORR\n",
                "BDUT  1.0000000000E-08 2.000000000E-13 335000 1090") > 0);
            assert(fprintf(out, "%6d%6d%6d%6dBDT%33sLEAP SECONDS\n", 4, 4, 1090, 0, "") > 0);
        }
        assert(fputs(line, out) >= 0);
    }
    assert(!ferror(in) && !fclose(in) && !fclose(out));
    assert(!rename(temp, E200_TX_B1I_FILE));
}

int main(void)
{
    assert(!mkdir(E200_TX_NAV_DIR, 0700) || errno == EEXIST);
    if (unlink(E200_TX_B1I_FILE)) assert(errno == ENOENT);
    const struct tx_point shanghai = {31.2304, 121.4737, 20};
    const struct tx_point antipode = {-31.2304, -58.5263, 20};
    struct tx_b1i_plan plan;
    assert(tx_b1i_plan("auto", &shanghai, &plan) == TX_B1I_NAV);
    assert(tx_b1i_plan("builtin", &shanghai, &plan) == TX_B1I_OK);
    assert(plan.scene.count == 8 && plan.scene.start.week == 1091);
    char builtin[64];
    snprintf(builtin, sizeof(builtin), "builtin,%s", plan.revision);
    const struct tx_point builtin_route[] = {shanghai, {31.2304, 121.5637, 20}};
    assert(tx_b1i_plan_track(builtin, builtin_route, 2, &plan) == TX_B1I_OK);
    assert(plan.seconds == 372 && plan.scene.path_points == 2);
    assert(tx_b1i_plan(builtin, &shanghai, &plan) == TX_B1I_OK);
    assert(tx_b1i_plan("builtin,00000000000000000000000000000000", &shanghai, &plan) == TX_B1I_CHANGED);
    assert(tx_b1i_plan("preset", &shanghai, &plan) == TX_B1I_OK);
    assert(plan.scene.count == 8 && plan.scene.start.week == 1090 && plan.scene.start.sow == 335429.5);
    assert(tx_b1i_plan("preset", &antipode, &plan) == TX_B1I_COVERAGE);
    upload(false);
    assert(tx_b1i_plan("auto", &shanghai, &plan) == TX_B1I_TIME);
    assert(tx_b1i_plan("1090,335430,0,0,4,4,1090,0", &shanghai, &plan) == TX_B1I_OK);
    upload(true);
    assert(tx_b1i_plan(builtin, &shanghai, &plan) == TX_B1I_OK);
    assert(tx_b1i_plan("auto", &shanghai, &plan) == TX_B1I_OK);
    assert(plan.scene.count == 8 && plan.scene.start.week == 1090 && plan.scene.start.sow == 335100.5);
    assert(fabs(plan.pages.utc.a0_s - (1e-8 - 2e-13 * 335000)) < 1e-19);
    assert(plan.pages.utc.a1_sps == 2e-13);
    assert(tx_b1i_plan("auto", &antipode, &plan) == TX_B1I_COVERAGE);
    assert(tx_b1i_plan("auto", &shanghai, &plan) == TX_B1I_OK);
    char replay[64];
    snprintf(replay, sizeof(replay), "auto,%s", plan.revision);
    assert(tx_b1i_plan(replay, &shanghai, &plan) == TX_B1I_OK);
    const struct tx_point route[] = {shanghai, shanghai, {31.2304, 121.5637, 20}};
    assert(tx_b1i_plan_track(replay, route, 3, &plan) == TX_B1I_OK);
    assert(plan.seconds > 300 && plan.scene.path_points == 2);
    const gnss_bds_static_scene *scene = &plan.scene;
    const double stop = scene->path[1].time_s;
    const double mid = (scene->path[0].time_s + stop) / 2;
    const gnss_bdt_time t = {scene->start.week, scene->start.sow + mid};
    double xyz[3], vel[3];
    gnss_bds_static_epoch epoch;
    assert(gnss_bds_static_at(scene, t, &epoch) == GNSS_OK);
    for (unsigned i = 0; i < 3; ++i) {
        xyz[i] = (scene->path[0].position_m[i] + scene->path[1].position_m[i]) / 2;
        vel[i] = 1.875 * (scene->path[1].position_m[i] - scene->path[0].position_m[i]) /
            (stop - scene->path[0].time_s);
    }
    for (unsigned i = 0; i < scene->count; ++i) {
        gnss_bds_range r0, r1;
        const gnss_bds_ephemeris *e = &scene->ephemerides[i];
        assert(gnss_bds_range_at(e, t, xyz, &r0) == GNSS_OK);
        assert(fabs(r0.pseudorange_m - epoch.channels[i].range.pseudorange_m) < 1e-5);
        double ahead[3];
        for (unsigned k = 0; k < 3; ++k) ahead[k] = xyz[k] + vel[k] * .001;
        assert(gnss_bds_range_at(e, (gnss_bdt_time){t.week, t.sow + .001}, ahead, &r1) == GNSS_OK);
        assert(fabs((r1.pseudorange_m - r0.pseudorange_m) / .001 - epoch.channels[i].range.pseudorange_rate_mps) < .01);
    }
    assert(gnss_bds_static_at(scene, (gnss_bdt_time){t.week, scene->start.sow + stop + 20}, &epoch) == GNSS_OK);
    gnss_bds_range final;
    assert(gnss_bds_range_at(&scene->ephemerides[0], epoch.receive_time, scene->path[1].position_m, &final) == GNSS_OK);
    assert(final.pseudorange_m == epoch.channels[0].range.pseudorange_m);
    assert(final.doppler_hz == epoch.channels[0].range.doppler_hz);
    /* All four records pass the first epoch, but one expires mid-route.
     * Checking just the first fix or counting different PRNs per epoch is not enough. */
    gnss_bds_ephemeris records[4];
    memcpy(records, scene->ephemerides, sizeof(records));
    records[0].transmission = (gnss_bdt_time){t.week, scene->start.sow - GNSS_BDS_REFERENCE_AGE_S + 120};
    gnss_bds_rinex_table limited = {.records = records, .count = 4, .global_iono = plan.iono};
    const struct tx_b1i_time start = {.week = (unsigned)t.week, .sow = scene->start.sow};
    struct tx_track_plan timed;
    struct tx_b1i_plan rejected;
    assert(tx_plan_track(route, 3, &timed));
    assert(tx_b1i_coverage(&limited, route, &start, 0, NULL, &rejected));
    assert(!tx_b1i_coverage(&limited, route, &start, timed.seconds, &timed, &rejected));
    assert(rejected.coverage_s == 135);
    /* Once the route is over the same validity check applies to a held endpoint. */
    gnss_bds_static_scene expiring = *scene;
    expiring.ephemerides[0].transmission = (gnss_bdt_time){t.week,
        scene->start.sow - GNSS_BDS_REFERENCE_AGE_S + plan.seconds + 10};
    const uint64_t fs = GNSS_BDS_B1I_BLOCK_RATE, at = (uint64_t)(plan.seconds + 11) * fs;
    gnss_bds_b1i_block block;
    assert(gnss_bds_b1i_build_block(&expiring, &plan.iono, &plan.pages, at, at + fs/10, &block) == GNSS_E_STALE);
    const struct tx_point too_long[] = {shanghai, antipode};
    assert(tx_b1i_plan_track(replay, too_long, 2, &plan) == TX_B1I_DURATION);
    upload(true); /* Same contents but replaced atomically by another upload. */
    assert(tx_b1i_plan(replay, &shanghai, &plan) == TX_B1I_CHANGED);
    assert(tx_b1i_plan_track(replay, route, 3, &plan) == TX_B1I_CHANGED);
    assert(!unlink(E200_TX_B1I_FILE) && !rmdir(E200_TX_NAV_DIR));
    return 0;
}
