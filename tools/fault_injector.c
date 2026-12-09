/*
 * fault_injector - drive the demo scenarios
 *
 *   fault_injector stall          arm watchdog, then stop kicking (hang)
 *   fault_injector crash          arm watchdog, then abort() (crash)
 *   fault_injector spike          inject an over-threshold accel sample
 *   fault_injector reset          clear SAFE_LOCKOUT
 *   fault_injector clear          clear jitter statistics
 *   fault_injector period <us>    change sample period
 *   fault_injector stress <n> [prio] [sec]
 *                                 n busy-loop threads at prio (default 10)
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <devctl.h>
#include "vdev_imu.h"

static int dev(void)
{
    int fd = open(VDEV_PATH, O_RDWR);
    if (fd == -1) { perror(VDEV_PATH); exit(1); }
    return fd;
}

static void cmd(int fd, int dcmd, void *p, size_t sz, const char *what)
{
    int rc = devctl(fd, dcmd, p, sz, NULL);
    printf("[fault] %s -> %s\n", what, rc == EOK ? "ok" : strerror(rc));
}

static volatile int stop;
static void *burn(void *a) { (void)a; volatile unsigned long x = 0; while (!stop) x++; return NULL; }

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s stall|crash|spike|reset|clear|period <us>|stress <n> [prio] [sec]\n", argv[0]);
        return 1;
    }
    const char *m = argv[1];

    if (!strcmp(m, "stress")) {
        int n    = argc > 2 ? atoi(argv[2]) : 4;
        int prio = argc > 3 ? atoi(argv[3]) : 10;
        int sec  = argc > 4 ? atoi(argv[4]) : 30;
        pthread_attr_t a;
        struct sched_param sp = { .sched_priority = prio };
        pthread_attr_init(&a);
        pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&a, SCHED_RR);
        pthread_attr_setschedparam(&a, &sp);
        pthread_t t[64];
        if (n > 64) n = 64;
        int started = 0;
        for (int i = 0; i < n; i++) {
            int rc = pthread_create(&t[started], &a, burn, NULL);
            if (rc != EOK) {
                fprintf(stderr, "[fault] pthread_create: %s (run as root for prio %d)\n",
                        strerror(rc), prio);
                break;
            }
            started++;
        }
        n = started;
        if (n == 0) return 1;
        printf("[fault] CPU stress: %d threads @ prio %d for %d s\n", n, prio, sec);
        sleep((unsigned)sec);
        stop = 1;
        for (int i = 0; i < n; i++) pthread_join(t[i], NULL);
        printf("[fault] stress done\n");
        return 0;
    }

    int fd = dev();

    if (!strcmp(m, "stall") || !strcmp(m, "crash")) {
        uint32_t ctrl = CTRL_ENABLE | CTRL_WD_ARM;
        int rc = devctl(fd, DCMD_VDEV_SET_CTRL, &ctrl, sizeof ctrl, NULL);
        if (rc != EOK) {
            printf("[fault] cannot arm watchdog: %s (stop safety_client first)\n", strerror(rc));
            return 1;
        }
        printf("[fault] watchdog armed by pid %d\n", getpid());
        for (int i = 0; i < 10; i++) {           /* behave for ~1 s */
            devctl(fd, DCMD_VDEV_KICK, NULL, 0, NULL);
            usleep(100000);
        }
        if (!strcmp(m, "crash")) {
            printf("[fault] simulating crash: abort()\n");
            fflush(stdout);
            abort();
        }
        printf("[fault] simulating hang: no more kicks\n");
        for (;;) pause();
    }
    else if (!strcmp(m, "spike"))  cmd(fd, DCMD_VDEV_INJECT_SPIKE, NULL, 0, "inject spike");
    else if (!strcmp(m, "reset"))  cmd(fd, DCMD_VDEV_RESET, NULL, 0, "reset lockout");
    else if (!strcmp(m, "clear"))  cmd(fd, DCMD_VDEV_CLEAR_STATS, NULL, 0, "clear stats");
    else if (!strcmp(m, "period") && argc > 2) {
        uint32_t us = (uint32_t)atoi(argv[2]);
        cmd(fd, DCMD_VDEV_SET_PERIOD, &us, sizeof us, "set period");
    }
    else { fprintf(stderr, "unknown mode\n"); return 1; }

    close(fd);
    return 0;
}
