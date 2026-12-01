/* E200 GP0 mailbox transport diagnostic. Only sends the checked-in fixture. */
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "gps1-fixture.h"

#define SEQ UINT32_C(0x80000000)
#define ABI_MASK UINT32_C(0x70ffc000)
#define ABI_TAG UINT32_C(0x00a10000)
#define COUNT_MASK UINT32_C(0x00003fff)
#define TIMEOUT_MS 100

enum opcode { BEGIN = 1, WORD = 2 };
enum status { MORE = 1, OK = 2, BAD_LEN = 3, BAD_HEADER = 4, BAD_CRC = 5, BAD_PROTO = 6 };

struct endpoint {
    int fd;
    volatile uint32_t *regs;
    size_t size;
};

static int read_map(const char *entry, const char *property, uint64_t *value)
{
    char path[128];
    if (snprintf(path, sizeof(path), "%s/maps/map0/%s", entry, property) >= (int)sizeof(path))
        return -1;
    FILE *file = fopen(path, "r");
    if (!file)
        return -1;
    int matched = fscanf(file, "%" SCNx64, value);
    fclose(file);
    return matched == 1 ? 0 : -1;
}

static int open_endpoint(struct endpoint *ep, const char *name, uint64_t addr, int writable)
{
    glob_t entries = {0};
    int status = -1;
    if (glob("/sys/class/uio/uio[0-9]*/name", 0, NULL, &entries) != 0)
        goto end;
    for (size_t i = 0; i < entries.gl_pathc; ++i) {
        const char *path = entries.gl_pathv[i];
        char label[64], dev[64], entry[64];
        FILE *file = fopen(path, "r");
        if (!file)
            continue;
        int matched = fscanf(file, "%63s", label);
        fclose(file);
        if (matched != 1 || strcmp(label, name) != 0)
            continue;
        size_t len = strlen(path) - strlen("/name");
        if (len >= sizeof(entry))
            break;
        memcpy(entry, path, len);
        entry[len] = '\0';
        uint64_t actual, size, offset;
        if (read_map(entry, "addr", &actual) || read_map(entry, "size", &size) ||
            read_map(entry, "offset", &offset) || actual != addr || size != 0x10000 || offset != 0)
            break;
        if (snprintf(dev, sizeof(dev), "/dev/%s", strrchr(entry, '/') + 1) >= (int)sizeof(dev))
            break;
        ep->fd = open(dev, (writable ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        if (ep->fd < 0 || (writable && flock(ep->fd, LOCK_EX | LOCK_NB) < 0))
            break;
        ep->size = (size_t)size;
        void *map = mmap(NULL, ep->size, PROT_READ | (writable ? PROT_WRITE : 0), MAP_SHARED, ep->fd, 0);
        if (map == MAP_FAILED)
            break;
        ep->regs = map;
        status = 0;
        break;
    }
end:
    globfree(&entries);
    if (status)
        fprintf(stderr, "Cannot access %s at 0x%08" PRIx64 "; check firmware, permissions or concurrent use\n", name, addr);
    return status;
}

static void close_endpoint(struct endpoint *ep)
{
    if (ep->regs)
        munmap((void *)ep->regs, ep->size);
    if (ep->fd >= 0)
        close(ep->fd);
}

static void mmio_sync(void)
{
#ifdef __arm__
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __sync_synchronize();
#endif
}

static int64_t monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int request(volatile uint32_t *tx, const volatile uint32_t *rx, uint32_t *seq,
                   enum opcode op, unsigned arg, uint32_t payload, enum status expect, unsigned count)
{
    int64_t start = monotonic_ms(), now;
    if (start < 0)
        return -1;
    if (op == WORD) {
        tx[0] = payload;
        mmio_sync();
    }
    *seq ^= SEQ;
    tx[2] = *seq | ((uint32_t)op << 28) | arg;
    mmio_sync();
    do {
        uint32_t response = rx[0];
        if ((response & ABI_MASK) != ABI_TAG) {
            fprintf(stderr, "Unexpected mailbox ABI: 0x%08" PRIx32 "\n", response);
            return -1;
        }
        if ((response & SEQ) == *seq) {
            if (((response >> 24) & 0xf) == (uint32_t)expect && (response & COUNT_MASK) == count)
                return 0;
            fprintf(stderr, "Unexpected PL response 0x%08" PRIx32 " (expected status %d, count %u)\n",
                    response, expect, count);
            return -1;
        }
        now = monotonic_ms();
    } while (now >= 0 && now - start < TIMEOUT_MS);
    fprintf(stderr, "No PL acknowledgment within %d ms (command %d, count %u)\n", TIMEOUT_MS, op, count);
    return -1;
}

static int check_frame(volatile uint32_t *tx, const volatile uint32_t *rx, uint32_t *seq,
                       enum status expect, size_t corrupt_at, const char *label)
{
    if (request(tx, rx, seq, BEGIN, sizeof(gps1_fixture), 0, MORE, 0))
        return -1;
    for (size_t i = 0; i < sizeof(gps1_fixture); i += 4) {
        uint32_t word = (uint32_t)gps1_fixture[i] | ((uint32_t)gps1_fixture[i + 1] << 8) |
                        ((uint32_t)gps1_fixture[i + 2] << 16) | ((uint32_t)gps1_fixture[i + 3] << 24);
        if (i == corrupt_at)
            word ^= 1;
        if (request(tx, rx, seq, WORD, 0, word,
                    i + 4 == sizeof(gps1_fixture) ? expect : MORE, i + 4))
            return -1;
    }
    printf("%s: %zu bytes, PL status %d\n", label, sizeof(gps1_fixture), expect);
    return 0;
}

int main(void)
{
    struct endpoint tx = {.fd = -1}, rx = {.fd = -1};
    int rc = 1;
    _Static_assert(sizeof(gps1_fixture) == 252, "update fixture offsets together with the self-test");
    if (open_endpoint(&tx, "gnss-mailbox-tx", UINT64_C(0x43c20000), 1) ||
        open_endpoint(&rx, "gnss-mailbox-rx", UINT64_C(0x43c30000), 0))
        goto end;
    uint32_t initial = rx.regs[0];
    if ((initial & ABI_MASK) != ABI_TAG) {
        fprintf(stderr, "Wrong PL mailbox signature: 0x%08" PRIx32 "\n", initial);
        goto end;
    }
    uint32_t seq = initial & SEQ;
    if (request(tx.regs, rx.regs, &seq, BEGIN, 43, 0, BAD_LEN, 0) ||
        request(tx.regs, rx.regs, &seq, WORD, 0, 0, BAD_PROTO, 0) ||
        check_frame(tx.regs, rx.regs, &seq, OK, SIZE_MAX, "valid GPS1") ||
        check_frame(tx.regs, rx.regs, &seq, BAD_CRC, 44, "corrupted payload") ||
        check_frame(tx.regs, rx.regs, &seq, BAD_HEADER, 0, "corrupted header") ||
        check_frame(tx.regs, rx.regs, &seq, OK, SIZE_MAX, "valid GPS1 after rejection"))
        goto end;
    puts("GNSS PS/PL mailbox OK");
    rc = 0;
end:
    close_endpoint(&rx);
    close_endpoint(&tx);
    return rc;
}
