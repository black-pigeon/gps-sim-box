#ifndef E200_UNIFIED_REGS_H
#define E200_UNIFIED_REGS_H

#include <stdint.h>

#define E200_REGS_BASE 0x43c10000u
#define E200_REGS_SHELL_ID 0x474e010cu
#define E200_REGS_ABI 1u
#define E200_REGS_CAPS 0x1fu
#define E200_REGS_CLOCK_CAP 0x434c4b02u
#define E200_REGS_CLOCK_CONTROL 0x20u
#define E200_REGS_B1I 0x40u

enum e200_unified_offset {
    E200_REGS_ID=0x00, E200_REGS_CLOCK_PROFILE=0x08,
    E200_REGS_VERSION=0x10, E200_REGS_FEATURES=0x14,
    E200_REGS_MAILBOX_TX=0x20, E200_REGS_MAILBOX_RX=0x30,
    E200_REGS_SESSION=0x40, E200_REGS_TRACE_CONTROL=0x50,
    E200_REGS_TRACE_DATA=0x60, E200_REGS_SESSION_STATUS=0x48,
    E200_REGS_CLOCK_FLAGS=0x78, E200_REGS_CLOCK_CYCLES=0x80, E200_REGS_CLOCK_DAC=0x88,
    E200_REGS_CLOCK_MODE=0xa0, E200_REGS_CLOCK_MODE_STATUS=0xa4
};

struct e200_web_registers {
    uint32_t flags, cycles, dac, session, features, clock_control;
};
enum e200_web_probe { E200_WEB_NO_MAP, E200_WEB_BAD_PROFILE, E200_WEB_CHANGING, E200_WEB_VERIFIED };
enum e200_web_probe e200_web_read_registers(struct e200_web_registers *out);
int e200_web_has_b1i(void);
enum e200_clock_apply { E200_CLOCK_APPLIED, E200_CLOCK_UNSUPPORTED, E200_CLOCK_BUSY, E200_CLOCK_UNCONFIRMED };
enum e200_clock_apply e200_web_configure_clock(unsigned mode, unsigned code,
    const char *session_lock, const char *tx_dirty);
#endif
