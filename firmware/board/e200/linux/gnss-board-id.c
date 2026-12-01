/* Read the shell identity through the standard GPIO character device. */
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <inttypes.h>
#include <linux/gpio.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BOARD_ID UINT32_C(0x474e0001)
#define BOARD_ID_BITS 32

/* Return a descriptor only for the AXI GPIO exported by our Linux DT. */
static int open_id(void)
{
    glob_t chips = {0};
    int found = -1;
    if (glob("/dev/gpiochip*", 0, NULL, &chips) == 0) {
        for (size_t i = 0; i < chips.gl_pathc; i++) {
            int fd = open(chips.gl_pathv[i], O_RDONLY | O_CLOEXEC);
            struct gpiochip_info chip = {0};
            struct gpioline_info line = {0};
            if (fd < 0)
                continue;
            if (ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &chip) == 0 &&
                chip.lines == BOARD_ID_BITS &&
                ioctl(fd, GPIO_GET_LINEINFO_IOCTL, &line) == 0 &&
                strcmp(line.name, "gnss-shell-id") == 0) {
                found = fd;
                break;
            }
            close(fd);
        }
    }
    globfree(&chips);
    return found;
}

int main(void)
{
    int fd = open_id();
    if (fd < 0) {
        fprintf(stderr, "GNSS shell GPIO not found; check the DT, driver and PL image\n");
        return 1;
    }
    struct gpiohandle_request req = {
        .flags = GPIOHANDLE_REQUEST_INPUT,
        .consumer_label = "gnss-board-id",
        .lines = BOARD_ID_BITS,
    };
    for (unsigned int i = 0; i < BOARD_ID_BITS; i++)
        req.lineoffsets[i] = i;
    if (ioctl(fd, GPIO_GET_LINEHANDLE_IOCTL, &req) < 0) {
        perror("request GNSS identity GPIO lines");
        close(fd);
        return 1;
    }
    close(fd);
    struct gpiohandle_data data = {0};
    if (ioctl(req.fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0) {
        perror("read GNSS identity");
        close(req.fd);
        return 1;
    }
    close(req.fd);
    uint32_t id = 0;
    for (unsigned int i = 0; i < BOARD_ID_BITS; i++)
        id |= (uint32_t)(data.values[i] != 0) << i;
    if (id != BOARD_ID) {
        fprintf(stderr, "wrong PL identity: 0x%08" PRIx32 " (expected 0x%08" PRIx32 ")\n", id, BOARD_ID);
        return 1;
    }
    printf("E200 GNSS shell OK: 0x%08" PRIx32 "\n", id);
    return 0;
}
