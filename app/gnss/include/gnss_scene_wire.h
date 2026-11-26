#ifndef GNSS_SCENE_WIRE_H
#define GNSS_SCENE_WIRE_H
#include "gnss_scene.h"
#include "gnss_wire.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t sample_origin;
    uint32_t generation;
    double amplitudes[GNSS_WIRE_CHANNELS]; /* Indexed by scene channel. */
} gnss_scene_wire_config;
/* Build one GPS1 frame for [first,first+samples) in scene samples. The frame
 * uses sample_origin+first as its absolute baseband sample. Only first=0
 * emits INIT. Later frames estimate rate slopes over the requested window
 * and do not load phase. Caller owns frame scheduling and queue lifetime.
 * On failure leaves out unchanged. No hardware or wall clock access. */
int gnss_scene_wire_frame(const gnss_scene *scene,const gnss_scene_wire_config *config,
    uint64_t first,uint64_t samples,gnss_wire_frame *out,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
