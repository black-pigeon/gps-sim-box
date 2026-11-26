#ifndef GNSS_NUMERIC_H
#define GNSS_NUMERIC_H
#include "gnss_navigation.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GNSS_CODE_PERIOD (UINT64_C(1023)<<32)
typedef struct {
    uint32_t sample_rate_hz;
    uint64_t code_epoch;
    double code_phase_chips,carrier_phase_cycles,code_hz,carrier_hz;
    double code_rate_hzps,carrier_rate_hzps,amplitude;
} gnss_numeric_input;
typedef struct {
    uint64_t code_epoch,code_phase,carrier_phase,code_step;
    int64_t carrier_step,code_delta,carrier_delta;
    uint32_t code_phase_low; /* extra fractional bits, retained across UPDATE */
    uint16_t amplitude;
} gnss_numeric;
/* Phase is modulo one carrier cycle or 1023 code chips. Code phase has
 * 64 fractional bits (code_phase is Q32.32, code_phase_low is its low word).
 * Both steps and deltas have 64 fractional bits. Deltas are per sample. */
/* Errors preserve output. Rounds the scaled double to nearest, ties away
 * from zero. Input phases must already be normalized. */
int gnss_numeric_quantize(const gnss_numeric_input *input,gnss_numeric *out,gnss_error *error);
int gnss_numeric_validate(const gnss_numeric *value,gnss_error *error);
int gnss_numeric_tick(gnss_numeric *value,gnss_error *error);
/* Fast constant-step advance; nonzero derivatives are rejected. */
int gnss_numeric_advance(gnss_numeric *value,uint64_t samples,gnss_error *error);
/* UPDATE phases (both code words) and epoch must be zero; copies rates, derivatives, amplitude. */
int gnss_numeric_update(gnss_numeric *state,const gnss_numeric *update,gnss_error *error);
#ifdef __cplusplus
}
#endif
#endif
