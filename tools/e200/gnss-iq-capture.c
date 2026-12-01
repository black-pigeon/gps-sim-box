// SPDX-License-Identifier: MIT
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "gnss-iq-uapi.h"

static int output(const void *buffer, size_t length)
{
    const char *data = buffer;

    while (length) {
        ssize_t n = write(STDOUT_FILENO, data, length);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        data += n;
        length -= (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct gnss_iq_arm arm = { .samples = GNSS_IQ_MAX_SAMPLES };
    char buffer[32768];
    size_t total = 0, expected;
    int fd, ret = 1;

    if (argc != 2 && argc != 3)
        goto usage;
    if (!strcmp(argv[1], "ramp"))
        arm.mode = GNSS_IQ_RAMP;
    else if (strcmp(argv[1], "gps"))
        goto usage;
    if (argc == 3) {
        char *end;
        unsigned long count;

        errno = 0;
        count = strtoul(argv[2], &end, 10);
        if (errno || end == argv[2] || *end || count == 0 || count > GNSS_IQ_MAX_SAMPLES)
            goto usage;
        arm.samples = (unsigned int)count;
    }
    if (isatty(STDOUT_FILENO)) {
        fputs("redirect binary capture stdout to a file or pipe\n", stderr);
        return 2;
    }
    fd = open("/dev/gnss-iq", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        perror("/dev/gnss-iq");
        return 1;
    }
    if (ioctl(fd, GNSS_IQ_ARM, &arm) < 0) {
        perror("GNSS_IQ_ARM");
        goto done;
    }
    fprintf(stderr, "IQ ARMED: mode=%s samples=%" PRIu32 "\n", argv[1], arm.samples);
    fflush(stderr);
    expected = sizeof(struct gnss_iq_header) + (size_t)arm.samples * 4;
    for (;;) {
        ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n < 0) {
            __u32 status;
            perror("IQ capture read");
            if (!ioctl(fd, GNSS_IQ_STATUS, &status))
                fprintf(stderr, "PL status=0x%08" PRIx32 "\n", status);
            goto done;
        }
        if (!n)
            break;
        if ((size_t)n > expected - total) {
            fputs("excess bytes from IQ driver\n", stderr);
            goto done;
        }
        if (output(buffer, (size_t)n) < 0) {
            perror("IQ output");
            goto done;
        }
        total += (size_t)n;
    }
    if (total != expected) {
        fprintf(stderr, "truncated capture: %zu of %zu bytes\n", total, expected);
        goto done;
    }
    fprintf(stderr, "IQ DONE: bytes=%zu\n", total);
    ret = 0;
done:
    close(fd);
    return ret;
usage:
    fprintf(stderr, "usage: %s ramp|gps [samples] > capture.iqcap\n", argv[0]);
    return 2;
}
