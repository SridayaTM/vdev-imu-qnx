/*
 * imu_monitor - live register/telemetry view of /dev/vdev_imu0
 * Read-only observer: never arms the watchdog. Survives driver restarts.
 *
 * Usage: imu_monitor [-c]   (-c clears jitter stats first)
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include "vdev_imu.h"

static int open_dev(void)
{
    int fd;
    while ((fd = open(VDEV_PATH, O_RDONLY)) == -1) {
        printf("\r[monitor] waiting for %s ...            ", VDEV_PATH);
        fflush(stdout);
        usleep(200000);
    }
    return fd;
}

int main(int argc, char **argv)
{
    int clear = (argc > 1 && strcmp(argv[1], "-c") == 0);
    int fd = open_dev();
    uint64_t last_boot = 0;
    vdev_sample_t s[64];

    if (clear)
        devctl(fd, DCMD_VDEV_CLEAR_STATS, NULL, 0, NULL);

    for (;;) {
        vdev_regs_t r;
        int rc = devctl(fd, DCMD_VDEV_GET_REGS, &r, sizeof r, NULL);
        if (rc != EOK) {                       /* driver died: reconnect */
            close(fd);
            printf("\n[monitor] driver lost (%s), reconnecting...\n", strerror(rc));
            fd = open_dev();
            continue;
        }
        if (last_boot && r.boot_count_hint != last_boot)
            printf("\n[monitor] *** driver restarted, reconnected ***\n");
        last_boot = r.boot_count_hint;

        /* drain samples so we show the latest */
        ssize_t n, got = 0;
        while ((n = read(fd, s, sizeof s)) > 0)
            got = n / (ssize_t)sizeof s[0];

        printf("\r%-8s %-16s | irq=%-8llu ovr=%-5llu jit(us) min=%6.1f avg=%6.1f max=%7.1f | ",
               (r.status & ST_SAFE_LOCKOUT) ? "LOCKOUT" :
               (r.status & ST_RUNNING) ? "RUN" : "IDLE",
               (r.status & ST_SAFE_LOCKOUT) ? vdev_lock_str(r.lockout_reason) :
               (r.status & ST_WD_ARMED) ? "wd-armed" : "",
               (unsigned long long)r.irq_count,
               (unsigned long long)r.overrun_count,
               r.jitter_min_ns == INT64_MAX ? 0.0 : r.jitter_min_ns / 1000.0,
               r.jitter_avg_ns / 1000.0,
               r.jitter_max_ns / 1000.0);
        if (got > 0)
            printf("ax=%5d ay=%5d az=%5d   ",
                   s[got - 1].ax, s[got - 1].ay, s[got - 1].az);
        else
            printf("(no output)              ");
        fflush(stdout);
        usleep(200000);
    }
}
