#ifndef GNSS_QUEUE_H
#define GNSS_QUEUE_H
#include "gnss_wire.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct gnss_queue gnss_queue;
enum { GNSS_QUEUE_READY=0,GNSS_QUEUE_RUNNING=1,GNSS_QUEUE_FAULT=2,GNSS_QUEUE_DONE=3,GNSS_QUEUE_DEPTH=8 };
typedef struct {
    uint64_t sample;
    uint32_t generation;
    unsigned state,pending;
    int fault;
} gnss_queue_info;
typedef struct {
    uint64_t sample;
    uint32_t generation;
    uint16_t mask;
    uint8_t silent;
    int fault;
    uint8_t svid[GNSS_WIRE_CHANNELS];
    int8_t sign[GNSS_WIRE_CHANNELS];
    gnss_numeric channel[GNSS_WIRE_CHANNELS];
} gnss_queue_sample;
/* Single-owner software consumer, eight pending frames plus one active frame.
 * Create/reset starts silent at the next output sample. INIT may be in the
 * future. Admitted UPDATEs exactly adjoin the last admitted frame, retaining
 * its generation, sample rate and channel mapping. Rejections do not mutate
 * the queue. Reset discards all frames and clears the latched fault. */
int gnss_queue_create(uint64_t first_sample,gnss_queue **out,gnss_error *error);
void gnss_queue_free(gnss_queue *queue);
int gnss_queue_reset(gnss_queue *queue,uint64_t first_sample,gnss_error *error);
int gnss_queue_push(gnss_queue *queue,const uint8_t *bytes,size_t length,gnss_error *error);
/* Marks an accepted frame as the last. Rejection leaves the queue open.
 * The marker belongs to the submission, not the GPS1 bytes. */
int gnss_queue_push_final(gnss_queue *queue,const uint8_t *bytes,size_t length,gnss_error *error);
int gnss_queue_get_info(const gnss_queue *queue,gnss_queue_info *out,gnss_error *error);
/* Emits the state at sample, then advances all phases once and sample by one.
 * Before INIT it emits silence. Missing the next frame at an active end or
 * numeric overflow latches FAULT, emits a zero/mask=0 snapshot, and returns
 * the fault code. Subsequent ticks stay silent. Unlike input validation
 * errors, these runtime failures intentionally update queue and output.
 * At the marked final end, DONE holds the sample counter and emits silence
 * without error. Otherwise reaching UINT64_MAX faults without wrapping.
 * No IQ, clocks, hardware, interpolation or device access. */
int gnss_queue_tick(gnss_queue *queue,gnss_queue_sample *out,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
