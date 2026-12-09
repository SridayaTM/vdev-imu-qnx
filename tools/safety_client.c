/*
 * safety_client - example consumer: a simulated motor controller that
 * arms the driver watchdog, kicks it, consumes IMU samples and drives a
 * (simulated) motor. Motor is forced OFF whenever the driver reports
 * SAFE_LOCKOUT or the driver disappears. Reconnects automatically.
 *
 * Usage: safety_client [kick_ms]   (default 50)
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <devctl.h>
#include "vdev_imu.h"

static int connect_and_arm(void)
{
    int fd;
    for (;;) {
        fd = open(VDEV_PATH, O_RDWR);
        if (fd != -1) {
            uint32_t ctrl = CTRL_ENABLE | CTRL_WD_ARM;
            if (devctl(fd, DCMD_VDEV_SET_CTRL, &ctrl, sizeof ctrl, NULL) == EOK)
                return fd;
            close(fd);
        }
        printf("[client] MOTOR OFF - waiting for driver...\n");
        usleep(300000);
    }
}

int main(int argc, char **argv)
{
    int kick_ms = argc > 1 ? atoi(argv[1]) : 50;
    if (kick_ms < 1 || kick_ms > 1000) {      /* also avoids 1000/kick_ms == 0 below */
        fprintf(stderr, "usage: %s [kick_ms 1..1000]\n", argv[0]);
        return 1;
    }
    int fd = connect_and_arm();
    int motor_on = 0, tick = 0;
    vdev_sample_t s[64];

    printf("[client] connected, watchdog armed, kick every %d ms\n", kick_ms);

    for (;;) {
        int rc = devctl(fd, DCMD_VDEV_KICK, NULL, 0, NULL);
        vdev_regs_t r;
        if (rc == EOK)
            rc = devctl(fd, DCMD_VDEV_GET_REGS, &r, sizeof r, NULL);

        if (rc != EOK) {
            if (motor_on) printf("[client] driver lost -> MOTOR OFF\n");
            motor_on = 0;
            close(fd);
            fd = connect_and_arm();
            printf("[client] reconnected to restarted driver\n");
            continue;
        }

        ssize_t n = read(fd, s, sizeof s);
        int fresh = n > 0;

        if (r.status & ST_SAFE_LOCKOUT) {
            if (motor_on)
                printf("[client] SAFE LOCKOUT (%s) -> MOTOR OFF\n",
                       vdev_lock_str(r.lockout_reason));
            motor_on = 0;
        } else if (fresh) {
            if (!motor_on) printf("[client] data OK -> MOTOR ON\n");
            motor_on = 1;
        }

        if (motor_on && fresh && ++tick % (1000 / kick_ms) == 0) {
            vdev_sample_t *l = &s[n / (ssize_t)sizeof s[0] - 1];
            printf("[client] motor ON  seq=%llu ax=%d gx=%d\n",
                   (unsigned long long)l->seq, l->ax, l->gx);
        }
        usleep((useconds_t)kick_ms * 1000);
    }
}
