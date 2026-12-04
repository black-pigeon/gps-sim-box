#define _GNU_SOURCE
#include <fcntl.h>
#include <grp.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "tx-common.h"

#ifndef E200_TX_RUNNER
#define E200_TX_RUNNER "/usr/lib/e200-gnss-web/tx-runner"
#endif
#ifndef E200_TX_DIRTY
#define E200_TX_DIRTY "/run/e200-gnss-tx/cleanup-required"
#endif
#ifndef E200_TX_LINK
#ifdef E200_WEB12
#define E200_TX_LINK "/etc/e200-gnss-web12-shielded-floor.conf"
#else
#define E200_TX_LINK "/etc/e200-gnss-tx-link.conf"
#endif
#endif
#ifndef E200_TX_SETUP_MS
#define E200_TX_SETUP_MS 30000
#endif
#ifndef E200_TX_STOP_MS
#define E200_TX_STOP_MS 8000
#endif

static struct {
    pid_t pid;
    int cancel_fd, events;
    int64_t deadline;
    struct tx_scene scene;
    char id[17], line[128];
    unsigned used;
    uint32_t pending_attenuation;
    int64_t attenuation_deadline;
    bool long_line, readback, armed, drained, quiet, clean, preflight, fault, cancel, timed_out, nav_expired;
    bool track_coverage;
    const char *b1i_preflight;
    const char *state, *cleanup, *reason;
} job = {.cancel_fd=-1, .events=-1, .state="idle", .cleanup="not_started", .reason="none"};
static volatile sig_atomic_t shutting_down;

static int64_t now_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void terminate(int signal_number)
{
    (void)signal_number;
    shutting_down = 1;
}

static void close_fd(int *fd)
{
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

static void cancel(bool timeout)
{
    if (!job.pid || job.cancel) return;
    job.timed_out = timeout;
    job.cancel = true;
    job.state = "stopping";
    job.deadline = now_ms() + E200_TX_STOP_MS;
    close_fd(&job.cancel_fd); /* EOF is sticky, even during radio init. */
}

static void event(const char *line)
{
    if (strncmp(line, "E200 WEB ", 9)) return;
    line += 9;
    if (!strncmp(line, "ATTEN ", 6)) {
        unsigned value;
        if (job.readback || job.armed || job.quiet || job.preflight || job.b1i_preflight ||
            !tx_uint(line + 6, E200_TX_ATTEN_LIMIT, &value) || value != job.scene.attenuation)
            job.fault = true;
        else job.readback = true;
    } else if (!strncmp(line, "SET_ATTEN ", 10)) {
        unsigned value;
        if (!job.pending_attenuation || job.drained || job.quiet ||
            !tx_uint(line + 10, E200_TX_ATTEN_LIMIT, &value) || value != job.pending_attenuation)
            job.fault = true;
        else {
            job.scene.attenuation = value;
            job.pending_attenuation = 0;
        }
    } else if (!strcmp(line, "ARM")) {
        if (!job.readback || job.armed || job.quiet || job.preflight || job.fault) job.fault = true;
        else {
            job.armed = true;
            if (!job.cancel) {
                job.state = "running";
                job.deadline = job.scene.continuous ? 0 : now_ms() + (int64_t)job.scene.seconds * 1000 + 7000;
            }
        }
    } else if (!strcmp(line, "DRAIN")) {
        if (!job.armed || job.drained || job.quiet || job.fault || job.scene.continuous) job.fault = true;
        else {
            job.drained = true;
            job.pending_attenuation = 0;
            if (!job.cancel) {
                job.state = "draining";
                job.deadline = now_ms() + E200_TX_STOP_MS;
            }
        }
    } else if (!strcmp(line, "NAV_EXPIRED")) {
        if (!job.scene.continuous || !job.armed || job.quiet) job.fault = true;
        else job.nav_expired = true;
    } else if (!strcmp(line, "QUIET")) {
        if (job.quiet || job.preflight) job.fault = true;
        else job.quiet = true;
    } else if (!strcmp(line, "CLEAN")) {
        if (!job.quiet || job.clean || job.preflight) job.fault = true;
        else job.clean = true;
    } else if (!strcmp(line, "TRACK_COVERAGE")) {
        if (!job.scene.auto_track || job.preflight || job.readback || job.armed || job.quiet || job.track_coverage)
            job.fault = true;
        else job.track_coverage = true;
    } else if (!strcmp(line, "B1I_NAV") || !strcmp(line, "B1I_TIME") || !strcmp(line, "B1I_COVERAGE") ||
               !strcmp(line, "B1I_CHANGED") || !strcmp(line, "B1I_DURATION")) {
        if (!job.scene.b1i || job.preflight || job.readback || job.armed || job.quiet || job.b1i_preflight)
            job.fault = true;
        else job.b1i_preflight = !strcmp(line, "B1I_NAV") ? "b1i_nav" :
            !strcmp(line, "B1I_TIME") ? "b1i_time" :
            !strcmp(line, "B1I_CHANGED") ? "b1i_changed" :
            !strcmp(line, "B1I_DURATION") ? "b1i_duration" : "b1i_coverage";
    } else if (!strcmp(line, "PREFLIGHT")) {
        if (job.preflight || job.readback || job.armed || job.quiet) job.fault = true;
        else job.preflight = true;
    } else job.fault = true;
    if (job.fault) cancel(false);
}

static void read_events(void)
{
    while (job.events >= 0) {
        char data[512];
        ssize_t count = read(job.events, data, sizeof(data));
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (count <= 0) {
            close_fd(&job.events);
            return;
        }
        for (ssize_t i = 0; i < count; ++i) {
            if (data[i] == '\n') {
                if (!job.long_line) {
                    job.line[job.used] = 0;
                    event(job.line);
                }
                job.used = 0;
                job.long_line = false;
            } else if (job.used < sizeof(job.line) - 1 && data[i]) job.line[job.used++] = data[i];
            else job.long_line = true;
        }
    }
}

static void reap(void)
{
    if (!job.pid) return;
    read_events();
    int status;
    if (waitpid(job.pid, &status, WNOHANG) != job.pid) return;
    read_events();
    close_fd(&job.events);
    close_fd(&job.cancel_fd);
    job.pid = 0;
    job.pending_attenuation = 0;
    bool complete = WIFEXITED(status) && job.quiet && job.clean;
    bool no_tx = WIFEXITED(status) && WEXITSTATUS(status) == 2 && job.preflight && !job.fault;
    if ((!complete && !no_tx) || unlink(E200_TX_DIRTY)) {
        job.state = "cleanup_unconfirmed";
        job.cleanup = "unconfirmed";
        job.reason = "cleanup";
        return;
    }
    job.cleanup = complete ? "confirmed" : "not_started";
    if (job.timed_out || job.fault) {
        job.state = "failed";
        job.reason = job.timed_out ? "deadline" : "evidence";
    } else if (job.nav_expired) {
        job.state = "failed";
        job.reason = "nav_expired";
    } else if (job.cancel) {
        job.state = "stopped";
        job.reason = "user_stop";
    } else if (complete && WEXITSTATUS(status) == 0 && job.armed && job.drained) {
        job.state = "done";
    } else {
        job.state = "failed";
        job.reason = no_tx ? (job.b1i_preflight ? job.b1i_preflight : job.track_coverage ? "track_coverage" : "preflight") : "runner_failed";
    }
}

static int launch(const struct tx_scene *scene)
{
    uint64_t nonce;
    int stop_pipe[2] = {-1, -1}, data_pipe[2] = {-1, -1};
    if (getrandom(&nonce, sizeof(nonce), 0) != sizeof(nonce) || pipe2(stop_pipe, O_CLOEXEC) ||
        fcntl(stop_pipe[1], F_SETFL, O_NONBLOCK) < 0 ||
        pipe2(data_pipe, O_CLOEXEC) || fcntl(data_pipe[0], F_SETFL, O_NONBLOCK) < 0) goto error;
    int latch = open(E200_TX_DIRTY, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (latch < 0) goto error;
    close(latch);
    char coordinates[TX_MAX_POINTS][3][32], seconds[8], attenuation[8], b1i[192];
    char *args[4 + 3 * TX_MAX_POINTS] = {E200_TX_RUNNER, seconds, attenuation};
    for (unsigned i = 0; i < scene->points; ++i) {
        snprintf(coordinates[i][0], 32, "%.17g", scene->point[i].lat);
        snprintf(coordinates[i][1], 32, "%.17g", scene->point[i].lon);
        snprintf(coordinates[i][2], 32, "%.17g", scene->point[i].height);
        for (unsigned k = 0; k < 3; ++k) args[3 + 3 * i + k] = coordinates[i][k];
    }
    if (scene->auto_track) strcpy(seconds, "auto");
    else snprintf(seconds, sizeof(seconds), "%u", scene->seconds);
    snprintf(attenuation, sizeof(attenuation), "%u", scene->attenuation);
    if (scene->b1i) snprintf(b1i, sizeof(b1i), "E200_WEB_B1I=%s,%s",
        scene->nav == TX_NAV_B1I_BUILTIN ? "builtin" : "auto", scene->b1i_revision);
    pid_t pid = fork();
    if (pid < 0) {
        (void)unlink(E200_TX_DIRTY);
        goto error;
    }
    if (!pid) {
        if (signal(SIGPIPE, SIG_DFL) == SIG_ERR || setpgid(0, 0) || dup2(stop_pipe[0], STDIN_FILENO) < 0 || dup2(data_pipe[1], STDOUT_FILENO) < 0)
            _exit(125);
        char *const env[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin", "LC_ALL=C",
            scene->continuous ? "E200_WEB_CONTINUOUS=1" : "E200_WEB_CONTINUOUS=0",
            scene->nav == TX_NAV_UPLOADED ? "E200_WEB_NAV=uploaded" :
            scene->nav == TX_NAV_RECENT ? "E200_WEB_NAV=recent" : "E200_WEB_NAV=legacy", scene->b1i ? b1i : NULL, NULL};
        execve(E200_TX_RUNNER, args, env);
        _exit(126);
    }
    (void)setpgid(pid, pid);
    close(stop_pipe[0]);
    close(data_pipe[1]);
    memset(&job, 0, sizeof(job));
    job.pid = pid;
    job.cancel_fd = stop_pipe[1];
    job.events = data_pipe[0];
    job.deadline = now_ms() + E200_TX_SETUP_MS;
    job.scene = *scene;
    job.state = "accepted";
    job.cleanup = "pending";
    job.reason = "none";
    snprintf(job.id, sizeof(job.id), "%016llx", (unsigned long long)nonce);
    return 0;
error:
    for (unsigned i = 0; i < 2; ++i) {
        close_fd(&stop_pipe[i]);
        close_fd(&data_pipe[i]);
    }
    return 1;
}

/* The board operator opts in after confirming DC isolation and input level.
 * This is a static link setting, not a shield-door monitor or web credential. */
static bool link_floor(unsigned *floor)
{
    int fd = open(E200_TX_LINK, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st;
    char line[32];
    ssize_t n = -1;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 022) == 0 &&
        st.st_size > 0 && st.st_size < (off_t)sizeof(line)) n = read(fd, line, sizeof(line));
    close(fd);
    if (n < 2 || n >= (ssize_t)sizeof(line) || line[n-1] != '\n' || memchr(line, 0, (size_t)n)) return false;
    line[n-1] = 0;
    if (!tx_uint(line, E200_TX_ATTEN_LIMIT, floor) || *floor % 250) return false;
#ifdef E200_WEB12
    return e200_web12_attenuation(*floor);
#else
    return true;
#endif
}

static void request(int fd, char *text)
{
    const char *id = NULL, *error = NULL;
    char code = 'o';
    unsigned floor = 0;
    bool enabled = link_floor(&floor);
    struct tx_scene scene = {0};
    enum tx_command command = tx_parse(text, &scene, &id);
    switch (command) {
    case TX_START:
        if (job.pid) error = "busy";
        else if (access(E200_TX_DIRTY, F_OK) == 0) error = "cleanup_unconfirmed";
        else if (!enabled) error = "link_not_configured";
        else if (scene.attenuation < floor) error = "below_link_floor";
        else if (shutting_down || launch(&scene)) error = "unavailable";
        else code = 'a';
        break;
    case TX_STOP:
        if (!job.pid || strcmp(job.id, id)) error = "no_matching_run";
        else { cancel(false); code = 'a'; }
        break;
#ifdef E200_WEB12
    case TX_ATTEN: {
        uint32_t requested = scene.attenuation;
        if (!job.pid || strcmp(job.id, id)) error = "no_matching_run";
        else if (strcmp(job.state, "running") || job.pending_attenuation) error = "attenuation_busy";
        else if (!enabled) error = "link_not_configured";
        else if (requested < floor) error = "below_link_floor";
        else if (write(job.cancel_fd, &requested, sizeof(requested)) != sizeof(requested)) error = "unavailable";
        else {
            job.pending_attenuation = requested;
            job.attenuation_deadline = now_ms() + 1500;
            code = 'a';
        }
        break;
    }
#endif
    case TX_STATUS: break;
    default: code = 'b'; error = "invalid_request"; break;
    }
    char reply[TX_REPLY_SIZE];
    int n;
    if (error) n = snprintf(reply, sizeof(reply), "%c{\"state\":\"%s\"}", code == 'b' ? code : 'c', error);
    else {
        char attenuation[10] = "null", pending[16] = "null", duration[16] = "null";
        if (!job.scene.continuous) snprintf(duration, sizeof(duration), "%u", job.scene.seconds);
        if (job.pending_attenuation) snprintf(pending, sizeof(pending), "%u", job.pending_attenuation);
        if (job.readback) snprintf(attenuation, sizeof(attenuation), "%u", job.scene.attenuation);
        n = snprintf(reply, sizeof(reply), "%c{\"state\":\"%s\",\"reason\":\"%s\",\"cleanup\":\"%s\","
            "\"run_id\":\"%s\",\"armed\":%s,\"drained\":%s,\"lat\":%.17g,\"lon\":%.17g,\"height_m\":%.17g,"
            "\"link_enabled\":%s,\"min_attenuation_mdb\":%u,\"mode\":\"%s\",\"signal\":\"%s\",\"points\":%u,\"end_lat\":%.17g,\"end_lon\":%.17g,\"continuous\":%s,\"duration_s\":%s,\"track_duration_s\":%u,\"nav\":\"%s\",\"attenuation_mdb\":%u,\"attenuation_readback_mdb\":%s,\"pending_attenuation_mdb\":%s",
            code, job.state, job.reason, job.cleanup, job.id, job.armed?"true":"false", job.drained?"true":"false",
            job.scene.point[0].lat, job.scene.point[0].lon, job.scene.point[0].height,
            enabled?"true":"false", floor,
            job.scene.points > 1 ? "track" : "static", job.scene.b1i ? "b1i" : "gps", job.scene.points,
            job.scene.point[job.scene.points ? job.scene.points - 1 : 0].lat,
            job.scene.point[job.scene.points ? job.scene.points - 1 : 0].lon,
            job.scene.continuous ? "true" : "false", duration, job.scene.points > 1 ? job.scene.seconds : 0,
            job.scene.nav == TX_NAV_B1I_BUILTIN ? "b1i_builtin" : job.scene.nav == TX_NAV_UPLOADED ? "uploaded" : job.scene.nav == TX_NAV_RECENT ? "recent" : "legacy",
            job.scene.attenuation, attenuation, pending);
        if (n < 0 || (size_t)n >= sizeof(reply)) return;
        if (job.scene.points > 1) {
            static const char key[] = ",\"waypoints\":[";
            if (sizeof(key) > sizeof(reply) - (size_t)n) return;
            memcpy(reply + n, key, sizeof(key) - 1);
            n += sizeof(key) - 1;
            for (unsigned i = 0; i < job.scene.points; ++i) {
                const struct tx_point *point = &job.scene.point[i];
                size_t remaining = sizeof(reply) - (size_t)n;
                int written = snprintf(reply + n, remaining, "%s[%.17g,%.17g,%.17g]",
                    i ? "," : "", point->lat, point->lon, point->height);
                if (written < 0 || (size_t)written >= remaining) return;
                n += written;
            }
            reply[n++] = ']';
        }
        if ((size_t)n + 1 >= sizeof(reply)) return;
        reply[n++] = '}';
    }
    if (n > 0 && (size_t)n < sizeof(reply)) (void)send(fd, reply, (size_t)n, MSG_NOSIGNAL);
}

int main(void)
{
    umask(0077);
    /* The init script owns the runtime directory; never unlink another server's socket. */
    int lock = open(E200_TX_SOCKET ".lock", O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) return 1;
    if (access(E200_TX_DIRTY, F_OK) == 0) {
        job.state = "cleanup_unconfirmed";
        job.cleanup = "unconfirmed";
        job.reason = "cleanup";
    }
    struct sigaction action = {.sa_handler = terminate};
    sigemptyset(&action.sa_mask);
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR || sigaction(SIGTERM, &action, NULL) || sigaction(SIGINT, &action, NULL)) return 1;
    int server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    struct sockaddr_un address = tx_address();
    (void)unlink(E200_TX_SOCKET);
    struct group *group = getgrnam("www-data");
    if (server < 0 || bind(server, (struct sockaddr *)&address, sizeof(address)) ||
        (geteuid() == 0 && (!group || chown(E200_TX_SOCKET, 0, group->gr_gid))) ||
        chmod(E200_TX_SOCKET, 0660) || listen(server, 16)) return 1;
    while (!shutting_down || job.pid) {
        reap();
        if (shutting_down) cancel(false);
        if (job.pid && !job.cancel && job.pending_attenuation && now_ms() >= job.attenuation_deadline)
            cancel(true);
        if (job.pid && job.deadline && now_ms() >= job.deadline) {
            if (!job.cancel) cancel(true);
            else {
                /* A stuck worker is never treated as quiet; the boot-local latch stays set. */
                (void)kill(-job.pid, SIGKILL);
                job.deadline = now_ms() + 1000;
            }
        }
        struct pollfd polls[] = {{shutting_down ? -1 : server, POLLIN, 0}, {job.events, POLLIN, 0}};
        if (poll(polls, 2, 25) <= 0 || !(polls[0].revents & POLLIN)) continue;
        int fd = accept4(server, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) continue;
        struct pollfd client = {fd, POLLIN, 0};
        char text[TX_REQUEST_SIZE];
        if (poll(&client, 1, 25) > 0) {
            ssize_t n = recv(fd, text, sizeof(text) - 1, MSG_TRUNC);
            if (n > 0 && (size_t)n < sizeof(text) && !memchr(text, 0, (size_t)n)) {
                text[n] = 0;
                request(fd, text);
            }
        }
        close(fd);
    }
    unlink(E200_TX_SOCKET);
    close(server);
    close(lock);
    return 0;
}
