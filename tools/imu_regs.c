/*
 * imu_regs - print the /dev/vdev_imu0 register file once (key=value).
 * Used by scripts/collect_evidence.sh to log test results.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include "vdev_imu.h"

int main(void)
{
    int fd = open(VDEV_PATH, O_RDONLY);
    if (fd == -1) {
        printf("error=%s\n", strerror(errno));
        return 1;
    }
    vdev_regs_t r;
    int rc = devctl(fd, DCMD_VDEV_GET_REGS, &r, sizeof r, NULL);
    close(fd);
    if (rc != EOK) {
        printf("error=%s\n", strerror(rc));
        return 1;
    }
    printf("state=%s\n", (r.status & ST_SAFE_LOCKOUT) ? "LOCKOUT" :
                         (r.status & ST_RUNNING) ? "RUN" : "IDLE");
    printf("lockout_reason=%s\n", vdev_lock_str(r.lockout_reason));
    printf("wd_armed=%d\n", (r.status & ST_WD_ARMED) ? 1 : 0);
    printf("ctrl=0x%x status=0x%x\n", r.ctrl, r.status);
    printf("sample_period_us=%u\n", r.sample_period_us);
    printf("sampler_prio=%u\n", r.sampler_prio);
    printf("threshold_mg=%u\n", r.threshold_mg);
    printf("wd_timeout_ms=%u\n", r.wd_timeout_ms);
    printf("irq_count=%llu\n", (unsigned long long)r.irq_count);
    printf("overrun_count=%llu\n", (unsigned long long)r.overrun_count);
    printf("samples_dropped=%llu\n", (unsigned long long)r.samples_dropped);
    printf("jitter_min_us=%.1f\n", r.jitter_min_ns == INT64_MAX ? 0.0 : r.jitter_min_ns / 1000.0);
    printf("jitter_avg_us=%.1f\n", r.jitter_avg_ns / 1000.0);
    printf("jitter_max_us=%.1f\n", r.jitter_max_ns / 1000.0);
    printf("driver_start_ns=%llu\n", (unsigned long long)r.boot_count_hint);
    return 0;
}
