#ifndef GNSS_WIRE_H
#define GNSS_WIRE_H
#include "gnss_numeric.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { GNSS_FRAME_INIT=1,GNSS_FRAME_UPDATE=2,
    GNSS_WIRE_CHANNELS=12,GNSS_WIRE_EVENTS=512,GNSS_WIRE_MAX_BYTES=44+80*GNSS_WIRE_CHANNELS+16*GNSS_WIRE_EVENTS };
typedef struct { uint8_t slot,svid;gnss_numeric value; } gnss_wire_channel;
typedef struct { uint64_t sample;uint8_t slot;int8_t sign; } gnss_wire_event;
typedef struct {
    uint16_t kind,channel_count,event_count;
    uint32_t sample_rate_hz,generation;
    uint64_t apply_sample,end_sample;
    gnss_wire_channel channel[GNSS_WIRE_CHANNELS];
    gnss_wire_event event[GNSS_WIRE_EVENTS];
} gnss_wire_frame;
/* GPS1 version 1 software format, explicit little endian. No struct dumps.
 * Windows are [apply,end), <=100ms; sorted active slots; globally ordered
 * (sample,slot) events, including an initial sign for each channel at apply.
 * Failed operations preserve data outputs. CRC protects bytes, not identity. */
uint32_t gnss_wire_crc32(const uint8_t *bytes,size_t length);
int gnss_wire_validate(const gnss_wire_frame *frame,gnss_error *error);
int gnss_wire_encode(const gnss_wire_frame *frame,uint8_t *bytes,size_t capacity,
    size_t *length,gnss_error *error);
int gnss_wire_decode(const uint8_t *bytes,size_t length,gnss_wire_frame *out,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
