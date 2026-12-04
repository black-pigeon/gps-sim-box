#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "builtin-replay.h"
#include "gnss_scene_wire.h"
#include "static_scene.h"

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    const gnss_gps_time recent = {E200_REPLAY_GPS_WEEK, E200_REPLAY_GPS_TOW};
    const gnss_gps_time *epoch = argc == 3 ? &recent : NULL;
    const gnss_e200_web_waypoint route[] = {
        {30.8228226, 121.0071971, 120},
        {30.8269535, 121.0659061, 120},
        {30.8269535, 121.0659061, 120},
        {30.8151606, 121.0638461, 120},
        {30.8107341, 121.0422164, 120},
    };
    gnss_scene *scene = NULL, *fixed = NULL;
    gnss_scene_config settings, end_settings;
    gnss_scene_info info;
    gnss_error error = {0};
    int rc = gnss_e200_web_tx_open_continuous(argv[1], route, 5, 0, epoch, &scene, &settings, &error);
    if (rc) fprintf(stderr, "Automatic route rejected: %s\n", error.message);
    assert(!rc);
    assert(!gnss_scene_get_info(scene, &info, &error) && info.sample_count == UINT64_MAX);
    assert(!gnss_e200_web_tx_open_continuous(argv[1], &route[4], 1, 0, epoch, &fixed, &end_settings, &error));
    gnss_scene_free(fixed);
    const unsigned fs = settings.sample_rate_hz;
    const unsigned times[] = {300, 387, 392, 400};
    for (unsigned i = 0; i < sizeof(times) / sizeof(*times); ++i) {
        gnss_scene_epoch at;
        gnss_range_result held;
        assert(!gnss_scene_epoch_at(scene, (uint64_t)times[i] * fs, &at, &error));
        assert(!gnss_range_at_with_atmosphere(&info.ephemerides[0], at.receive_time, end_settings.receiver_m,
                                             end_settings.velocity_mps, &settings.atmosphere, &held, &error));
        double delta = fabs(at.channel[0].range.pseudorange_m - held.pseudorange_m);
        if (times[i] < 387) assert(delta > 1.0);
        else assert(delta < .01);
    }
    gnss_scene_wire_config wire = {.generation = 1};
    for (unsigned ch = 0; ch < info.channels; ++ch) wire.amplitudes[ch] = .02;
    gnss_wire_frame frame;
    const unsigned step = fs / 10;
    for (uint64_t first = 0; first < (uint64_t)400 * fs; first += step) {
        rc = gnss_scene_wire_frame(scene, &wire, first, step, &frame, &error);
        if (rc) fprintf(stderr, "Frame at %.1f s failed: %s\n", (double)first / fs, error.message);
        assert(!rc && frame.apply_sample == first && frame.end_sample == first + step);
        assert(frame.kind == (first ? GNSS_FRAME_UPDATE : GNSS_FRAME_INIT));
    }
    gnss_scene_free(scene);
    const gnss_e200_web_waypoint beyond_coverage[] = {{30.8228226, 121.0071971, 120}, {30, 155, 120}};
    assert(gnss_e200_web_tx_open_continuous(argv[1], beyond_coverage, 2, 0, epoch, &scene, &settings, &error) == GNSS_E_STALE);
    puts("Generated 400 seconds with continuous frames; endpoint held after 387 s; out-of-coverage route rejected.");
}
