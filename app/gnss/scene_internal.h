#ifndef GNSS_SCENE_INTERNAL_H
#define GNSS_SCENE_INTERNAL_H
#include "gnss_scene.h"
struct gnss_scene {
    gnss_scene_config config;
    gnss_scene_info info;
    gnss_lnav_stream navigation[8];
    uint32_t *words[8];
};
int gnss_scene_channel_at(const gnss_scene *scene,unsigned channel,uint64_t sample,
    gnss_channel_epoch *out,gnss_error *error);
#endif
