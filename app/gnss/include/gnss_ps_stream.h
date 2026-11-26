#ifndef GNSS_PS_STREAM_H
#define GNSS_PS_STREAM_H
#include "gnss_scene_wire.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct gnss_ps_stream gnss_ps_stream;
typedef struct {
    gnss_scene_wire_config wire;
    uint64_t frame_samples;
    unsigned low_water,high_water;
} gnss_ps_stream_config;
typedef struct {
    uint64_t next_sample,end_sample,frames_submitted;
} gnss_ps_stream_info;

/* Accept the whole frame and final marker together, or reject both. The
 * buffer belongs to the stream and is only borrowed during the callback.
 * The callback may report backpressure with GNSS_E_CAPACITY. */
typedef int (*gnss_ps_submit_fn)(void *context,const uint8_t *bytes,size_t length,
    int final,gnss_error *error);

/* The scene must outlive the stream; configuration is copied. A frame is
 * 1..floor(Fs/10) samples; watermarks satisfy low < high <= GNSS_QUEUE_DEPTH. */
int gnss_ps_stream_open(const gnss_scene *scene,const gnss_ps_stream_config *config,
    gnss_ps_stream **out,gnss_error *error);
void gnss_ps_stream_free(gnss_ps_stream *stream);
int gnss_ps_stream_get_info(const gnss_ps_stream *stream,gnss_ps_stream_info *out,gnss_error *error);

/* Single owner, no reentry. Sample pending occupancy after the last call.
 * At or below low, fill to high or scene end. If submission fails, earlier
 * accepted frames remain committed and the rejected bytes are retried on
 * the next eligible call. A completed stream submits nothing further.
 * Timing, queue polling and fault/stop control belong to the caller. */
int gnss_ps_stream_service(gnss_ps_stream *stream,unsigned pending,gnss_ps_submit_fn submit,
    void *context,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
