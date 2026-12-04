#ifndef E200_B1I_PROTOCOL_H
#define E200_B1I_PROTOCOL_H
#include "gnss_bds_runs.h"
#include "e200_v3_protocol.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { E200_B1I_LANES = 8, E200_B1I_BYTES = 3948 };
int e200_b1i_encode(const gnss_bds_b1i_block *block, uint32_t generation, unsigned amplitude,
                    int init, uint8_t out[E200_B1I_BYTES], size_t *length);
int e200_b1i_submit(struct e200_transport *transport, const uint8_t *data, size_t size, gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
