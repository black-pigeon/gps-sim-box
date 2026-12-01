/* SPDX-License-Identifier: MIT */
#ifndef GNSS_IQ_UAPI_H
#define GNSS_IQ_UAPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define GNSS_IQ_RATE 7680000U
#define GNSS_IQ_MAX_SAMPLES 1536000U
#define GNSS_IQ_GPS 0U
#define GNSS_IQ_RAMP 1U
#define GNSS_IQ_FORMAT_VERSION 1U
#define GNSS_IQ_MAGIC 0x51493245U /* E2IQ, in little endian */
#define GNSS_IQ_DONE (1U << 31)

struct gnss_iq_arm {
    __u32 samples;
    __u32 mode;
};

/* Wire format: this 32-byte header followed by exactly samples SC16LE pairs. */
struct gnss_iq_header {
    __le32 magic;
    __le32 version;
    __le32 mode;
    __le32 rate;
    __le64 first;
    __le32 samples;
    __le32 status;
};

#define GNSS_IQ_ARM _IOW('I', 0x30, struct gnss_iq_arm)
#define GNSS_IQ_STATUS _IOR('I', 0x31, __u32)
#endif
