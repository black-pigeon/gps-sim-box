#ifndef GNSS_E200_V3_PROTOCOL_H
#define GNSS_E200_V3_PROTOCOL_H
#include "gnss_ps_stream.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { E200_SEQ=0x80000000u, E200_ABI_MASK=0x70ffc000u, E200_ABI=0x00a20000u,
    E200_V4_ABI=0x00a30000u, E200_COUNT_MASK=0x3fffu };
enum { E200_BEGIN=1, E200_WORD=2, E200_ARM=3, E200_CLEAR=4, E200_READ=5 };
enum { E200_MORE=1, E200_OK=2, E200_CRC=5, E200_FULL=7 };
enum { E200_IDLE=0, E200_RUN=1, E200_DONE=2, E200_FAULT=3 };

typedef int (*e200_request_fn)(void *, unsigned, unsigned, uint32_t, uint32_t *, gnss_error *);
struct e200_transport { e200_request_fn request; void *context; };

int e200_a3_submit_raw(struct e200_transport *transport, const uint8_t *bytes, size_t size, int final,
                       gnss_error *error);

int gnss_e200_v3_submit(void *opaque, const uint8_t *bytes, size_t size, int final, gnss_error *error);
int gnss_e200_v4_submit(void *opaque, const uint8_t *bytes, size_t size, int final, gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
