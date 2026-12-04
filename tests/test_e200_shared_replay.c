#include <assert.h>
#include <stdio.h>
#include "static_scene.h"
#include "tx-b1i.h"

int main(int argc, char **argv)
{
    assert(argc == 2);
    const gnss_gps_time gpst = {E200_REPLAY_GPS_WEEK, E200_REPLAY_GPS_TOW};
    const gnss_e200_web_waypoint gps[] = {
        {30.9324695,121.500523,0}, {30.9654739,121.6762966,0},
        {31.1185595,121.6570714,0}, {31.1114994,121.4291149,0}
    };
    struct tx_point bds[4];
    for (unsigned i = 0; i < 4; ++i)
        bds[i] = (struct tx_point){gps[i].lat, gps[i].lon, gps[i].height_m};
    gnss_rinex_table gps_nav = {0};
    gnss_bds_rinex_table bds_nav = {0};
    assert(!gnss_rinex_read(argv[1], &gps_nav, NULL));
    assert(!tx_b1i_read(E200_TX_B1I_BUILTIN_FILE, &bds_nav, NULL));
    gnss_scene_config cfg;
    gnss_scene *scene = NULL;
    struct tx_b1i_plan plan = {0};
    for (unsigned count = 1; count <= 4; count += 3) {
        assert(!gnss_e200_web_tx_open_continuous(argv[1], gps, count, 0, &gpst, &scene, &cfg, NULL));
        assert(cfg.start.week == 2447 && cfg.start.tow == 263118);
        gnss_scene_info info;
        assert(!gnss_scene_get_info(scene, &info, NULL) && info.channels >= 4);
        unsigned g31 = 0;
        for (unsigned i = 0; i < info.channels; ++i) {
            const gnss_ephemeris *e = &info.ephemerides[i];
            assert(e->has_transmission_time && e->transmission.week == gpst.week && e->transmission.tow <= gpst.tow);
            if (info.ephemerides[i].svid != 31) continue;
            if (info.ephemerides[i].iode != 114)
                fprintf(stderr, "G31 got IODE=%d; expected IODE=114 already broadcast at start\n",
                        info.ephemerides[i].iode);
            assert(info.ephemerides[i].iode == 114);
            ++g31;
        }
        assert(g31 == 1);
        assert(tx_b1i_plan_track("builtin", bds, count, &plan) == TX_B1I_OK);
        assert(plan.scene.count == 8);
        assert(cfg.start.week == plan.scene.start.week + 1356 &&
               cfg.start.tow - gps_nav.header.iono_utc.delta_tls == plan.scene.start.sow - bds_nav.leap_before);
        const unsigned end = count > 1 ? plan.seconds : 120;
        assert(end == (count > 1 ? 2152 : 120));
        gnss_scene_epoch epoch;
        assert(!gnss_scene_epoch_at(scene, (uint64_t)end * cfg.sample_rate_hz, &epoch, NULL));
        gnss_scene_free(scene);
        gnss_bds_b1i_block block;
        const uint64_t last = (uint64_t)end * GNSS_BDS_B1I_BLOCK_RATE;
        assert(!gnss_bds_b1i_build_block(&plan.scene, &plan.iono, &plan.pages, last,
                                         last + GNSS_BDS_B1I_BLOCK_RATE / 10, &block));
    }
    const gnss_e200_web_waypoint uncovered[] = {gps[0], {30,124.5,0}};
    const struct tx_point bds_uncovered[] = {bds[0], {gps[0].lat,123.46,0}};
    assert(gnss_e200_web_tx_open_continuous(argv[1], uncovered, 2, 0, &gpst,
                                           &scene, &cfg, NULL) == GNSS_E_STALE);
    assert(tx_b1i_plan_track("builtin", bds_uncovered, 2, &plan) == TX_B1I_COVERAGE);
    gnss_bds_rinex_free(&bds_nav);
    gnss_rinex_free(&gps_nav);
}
