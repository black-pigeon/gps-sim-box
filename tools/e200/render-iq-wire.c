// SPDX-License-Identifier: MIT
// Independent integer replay from submitted GPS1 frame bytes, with no RTL or hardware access.
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "gnss_queue.h"

#define COUNT_MAX 1536000U
#define RATE 7680000U
#define LUT_LEN 1024U

static int table(FILE *file, uint32_t ca[LUT_LEN], int16_t sine[LUT_LEN])
{
    for (unsigned k = 0; k < LUT_LEN; ++k) {
        if (fscanf(file, "%" SCNx32, &ca[k]) != 1)
            return -1;
        sine[k] = (int16_t)lround(32767 * sin(2 * acos(-1.0) * k / LUT_LEN));
    }
    return 0;
}

static uint32_t get32(const uint8_t *b)
{
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static int frame(FILE *file, uint8_t *b, size_t *length, gnss_wire_frame *decoded, gnss_error *e)
{
    if (fread(b, 1, 12, file) != 12)
        return -1;
    size_t len = get32(b+8);
    if (len < 44 || len > GNSS_WIRE_MAX_BYTES || fread(b+12, 1, len-12, file) != len-12 ||
        gnss_wire_decode(b, len, decoded, e) || decoded->sample_rate_hz != RATE)
        return -1;
    *length = len;
    return 0;
}

static int scale(int16_t lut, uint16_t amplitude)
{
    int32_t product = (int32_t)lut * amplitude;
    return product >= 0 ? product / 32768 : (product - 32767) / 32768;
}

static uint16_t sat(int v)
{
    return (uint16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static int replay(FILE *input, FILE *ca_file, unsigned n_samples)
{
    uint32_t ca[LUT_LEN];
    int16_t sine[LUT_LEN];
    gnss_wire_frame f;
    gnss_queue *queue = NULL;
    gnss_error e = {0};
    uint8_t b[GNSS_WIRE_MAX_BYTES];
    size_t len;
    int rc = 1;

    if (table(ca_file, ca, sine) || frame(input, b, &len, &f, &e) || f.kind != GNSS_FRAME_INIT ||
        gnss_queue_create(f.apply_sample, &queue, &e) || gnss_queue_push(queue, b, len, &e))
        goto end;
    uint64_t first = f.apply_sample;
    if (first > UINT64_MAX - n_samples)
        goto end;
    for (unsigned n = 0; n < n_samples; ++n) {
        uint64_t sample = first + n;
        gnss_queue_sample v;
        if (sample == f.end_sample &&
            (frame(input, b, &len, &f, &e) || gnss_queue_push(queue, b, len, &e)))
            goto end;
        if (gnss_queue_tick(queue, &v, &e) || v.silent || v.sample != sample)
            goto end;
        int i = 0, q = 0;
        for (unsigned k = 0; k < GNSS_WIRE_CHANNELS; ++k) {
            if (!(v.mask & (1U << k)))
                continue;
            const gnss_numeric *ch = &v.channel[k];
            unsigned chip = (unsigned)(ch->code_phase >> 32);
            unsigned phase = (unsigned)(ch->carrier_phase >> 54);
            int sign = ((ca[chip] >> (v.svid[k]-1)) & 1U) ? -v.sign[k] : v.sign[k];
            i += sign * scale(sine[(phase+256) % LUT_LEN], ch->amplitude);
            q += sign * scale(sine[phase], ch->amplitude);
        }
        uint16_t si = sat(i), sq = sat(q);
        const uint8_t pair[] = { (uint8_t)si, (uint8_t)(si >> 8), (uint8_t)sq, (uint8_t)(sq >> 8) };
        if (fwrite(pair, 1, sizeof(pair), stdout) != sizeof(pair))
            goto end;
    }
    rc = fflush(stdout) != 0;
    if (!rc)
        fprintf(stderr, "IQ reference: first=%" PRIu64 " samples=%u\n", first, n_samples);
end:
    if (rc)
        fprintf(stderr, "Unable to replay GPS1 frames%s%s\n", e.message[0] ? ": " : "", e.message);
    gnss_queue_free(queue);
    return rc;
}

int main(int argc, char **argv)
{
    char *end;
    unsigned long count;
    if (argc != 4)
        goto usage;
    errno = 0;
    count = strtoul(argv[3], &end, 10);
    if (errno || end == argv[3] || *end || !count || count > COUNT_MAX)
        goto usage;
    FILE *input = fopen(argv[1], "rb");
    FILE *ca = fopen(argv[2], "r");
    int ret = 1;
    if (input && ca)
        ret = replay(input, ca, (unsigned)count);
    else
        perror("open reference input");
    if (input)
        fclose(input);
    if (ca)
        fclose(ca);
    return ret;
usage:
    fprintf(stderr, "usage: %s frames.gps1 gps_ca_v3.mem samples > ref.sc16le\n", argv[0]);
    return 2;
}
