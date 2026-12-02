#define _GNU_SOURCE
#include <fcntl.h>
#include <grp.h>
#include <inttypes.h>
#include <poll.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include "tx-common.h"
#include "e200_unified_regs.h"
#include "e200_v3.h"

#ifndef E200_TX_DIRTY
#define E200_TX_DIRTY "/run/e200-gnss-tx/cleanup-required"
#endif
#ifndef E200_PL_STATE
#define E200_PL_STATE "/sys/class/fpga_manager/fpga0/state"
#endif
#ifndef E200_PL_LOCK
#define E200_PL_LOCK "/run/e200-lvds.lock"
#endif
#ifndef E200_REF_LOCK
#define E200_REF_LOCK "/run/e200-clock-ref.lock"
#endif
#ifndef E200_SESSION_LOCK
#define E200_SESSION_LOCK "/run/e200-lvds-session.lock"
#endif

static int open_lock(const char *path, int mode)
{
    int fd = open(path, O_RDONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0 && flock(fd, mode | LOCK_NB)) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool fpga_operating(void)
{
    char buf[16];
    int fd = open(E200_PL_STATE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    return n == 10 && !memcmp(buf, "operating\n", 10);
}

static void clock_status(char *reply, size_t size)
{
    int pl = open_lock(E200_PL_LOCK, LOCK_SH);
    struct e200_web_registers r = {0};
    enum e200_web_probe probe = E200_WEB_NO_MAP;
    bool legacy = false;
    if (pl >= 0) {
        if (fpga_operating()) {
            probe = e200_web_read_registers(&r);
            if (probe == E200_WEB_NO_MAP) legacy = gnss_e200_ab_nav_shell() == 0x474e000cu;
        }
        close(pl);
    }
    if (probe != E200_WEB_VERIFIED) {
        const char *state = legacy || probe == E200_WEB_BAD_PROFILE ? "unsupported" : "unavailable";
        snprintf(reply, size, "o{\"state\":\"%s\"}", state);
        return;
    }
    static const char *const modes[] = {"manual", "10mhz", "pps", "unknown"};
    bool supported = (r.features & E200_REGS_CLOCK_CONTROL) != 0;
    bool valid = (r.flags & 3u) == 3u;
    char ppb[24] = "null", dac[8] = "null";
    if (valid) snprintf(ppb, sizeof(ppb), "%" PRId64, 5 * ((int64_t)r.cycles - 200000000));
    if (r.dac & 0x20000u) snprintf(dac, sizeof(dac), "%u", r.dac & 0xffffu);
    snprintf(reply, size, "o{\"state\":\"available\",\"clock\":{\"mode\":\"%s\",\"reference\":\"%s\","
        "\"valid\":%s,\"error_ppb\":%s,\"dac\":%s,\"dac_busy\":%s,\"locked\":%s,\"holdover\":%s,\"limited\":%s}}",
        supported ? modes[r.clock_control & 3u] : "legacy", (r.flags & 4u) ? "pps" : "10mhz",
        valid ? "true" : "false", ppb, dac, (r.dac & 0x10000u) ? "true" : "false",
        (r.clock_control & 8u) ? "true" : "false", (r.clock_control & 16u) ? "true" : "false",
        (r.clock_control & 32u) ? "true" : "false");
}

static void apply_clock(char *reply, size_t size, unsigned mode, unsigned code)
{
    int pl = open_lock(E200_PL_LOCK, LOCK_SH);
    int ref = -1;
    enum e200_clock_apply result = E200_CLOCK_BUSY;
    if (pl >= 0 && fpga_operating()) {
        ref = open_lock(E200_REF_LOCK, LOCK_EX);
        if (ref >= 0 && access(E200_TX_DIRTY, F_OK) == -1 && errno == ENOENT)
            result = e200_web_configure_clock(mode, code, E200_SESSION_LOCK, E200_TX_DIRTY);
    }
    if (ref >= 0) close(ref);
    if (pl >= 0) close(pl);
    const char *state = "clock_busy";
    switch (result) {
    case E200_CLOCK_APPLIED: state = "applied"; break;
    case E200_CLOCK_UNSUPPORTED: state = "clock_unsupported"; break;
    case E200_CLOCK_UNCONFIRMED: state = "clock_unconfirmed"; break;
    case E200_CLOCK_BUSY: break;
    }
    snprintf(reply, size, "%c{\"state\":\"%s\"}", result == E200_CLOCK_APPLIED ? 'o' : 'c', state);
}

static void respond(int fd)
{
    struct pollfd client = {fd, POLLIN, 0};
    if (poll(&client, 1, 25) <= 0) return;
    char request[64], reply[TX_REPLY_SIZE];
    ssize_t n = recv(fd, request, sizeof(request) - 1, MSG_TRUNC);
    if (n <= 0 || (size_t)n >= sizeof(request) || memchr(request, 0, (size_t)n)) return;
    request[n] = 0;
    struct tx_scene command = {0};
    const char *id = NULL;
    switch (tx_parse(request, &command, &id)) {
    case TX_STATUS: clock_status(reply, sizeof(reply)); break;
    case TX_CLOCK: apply_clock(reply, sizeof(reply), command.clock_mode, command.clock_dac); break;
    default: strcpy(reply, "b{\"state\":\"invalid_request\"}"); break;
    }
    (void)send(fd, reply, strlen(reply), MSG_NOSIGNAL);
}

int main(void)
{
    umask(0077);
    int lock = open_lock(E200_CLOCK_SOCKET ".lock", LOCK_EX);
    if (lock < 0) return 1;
    int server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = E200_CLOCK_SOCKET};
    struct group *group = getgrnam("www-data");
    if (server < 0) return 1;
    (void)unlink(E200_CLOCK_SOCKET);
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) ||
        (geteuid() == 0 && (!group || chown(E200_CLOCK_SOCKET, 0, group->gr_gid))) ||
        chmod(E200_CLOCK_SOCKET, 0660) || listen(server, 8)) return 1;
    for (;;) {
        int fd = accept4(server, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR) continue;
            return 1;
        }
        respond(fd);
        close(fd);
    }
}
