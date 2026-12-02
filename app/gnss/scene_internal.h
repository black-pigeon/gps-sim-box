#ifndef GNSS_SCENE_INTERNAL_H
#define GNSS_SCENE_INTERNAL_H
#include "gnss_scene.h"
struct gnss_scene_extension {
    gnss_page_bank pages;
    gnss_lnav_stream cache[12][2];
    uint32_t words[12][2][50];
};
struct gnss_scene {
    gnss_scene_config config;
    gnss_scene_info info;
    unsigned points;
    gnss_scene_waypoint path[GNSS_SCENE_MAX_WAYPOINTS];
    gnss_lnav_stream navigation[12];
    uint32_t *words[12];
    struct gnss_scene_extension *extension;
};
int gnss_scene_channel_at(const gnss_scene *scene,unsigned channel,uint64_t sample,
    gnss_channel_epoch *out,gnss_error *error);
int gnss_scene_symbol_at(const gnss_scene *scene,unsigned channel,uint64_t sample,
    gnss_lnav_sample *out,gnss_error *error);
#endif
