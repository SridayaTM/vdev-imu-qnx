/*
 * vdev_imu.c - user-space QNX 8.0 resource manager for /dev/vdev_imu0
 *
 *  - Pulse-driven sampler thread (timer_create + MsgReceivePulse) at
 *    SCHED_FIFO priority, measuring period jitter with ClockCycles().
 *  - Register file + commands over devctl(), samples over read().
 *  - Safety supervisor: heartbeat watchdog, client-death detection
 *    (io_close_ocb), accel threshold trip -> STATUS_SAFE_LOCKOUT.
 *
 * Usage: vdev_imu [-t period_us] [-p sampler_prio] [-T threshold_mg] [-w wd_ms]
 */
#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>

#include "vdev_imu.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RING_N           1024
#define PULSE_CODE_TICK  (_PULSE_CODE_MINAVAIL + 1)
#define READ_BATCH_MAX   64

/* Initialised in main() with PTHREAD_PRIO_INHERIT: the prio-60 sampler and the
 * low-priority devctl/read handlers share this lock. Without priority
 * inheritance, a low-priority holder preempted by CPU load would block the
 * sampler (priority inversion) and corrupt the jitter measurement. */
static pthread_mutex_t g_lock;
static vdev_regs_t     g_regs;
static vdev_sample_t   g_ring[RING_N];
static uint64_t        g_head;            /* next seq to write */
static iofunc_ocb_t   *g_wd_owner;        /* ocb that armed the watchdog */
static uint64_t        g_last_kick_ns;
static uint64_t        g_cps;             /* ClockCycles per second */
static int             g_period_dirty;
static int             g_spike_pending;
static int64_t         g_jit_sum_ns;
static uint64_t        g_jit_n;

static iofunc_attr_t            g_attr;
static resmgr_connect_funcs_t   g_connect_funcs;
static resmgr_io_funcs_t        g_io_funcs;

/* ------------------------------------------------------------------ */

static uint64_t cyc_to_ns(uint64_t c)
{
    /* split to avoid 64-bit overflow */
    return (c / g_cps) * 1000000000ull + ((c % g_cps) * 1000000000ull) / g_cps;
}

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void trip_lockout(uint32_t reason)   /* call with g_lock held */
{
    if (!(g_regs.status & ST_SAFE_LOCKOUT)) {
        g_regs.status |= ST_SAFE_LOCKOUT;
        g_regs.lockout_reason = reason;
        fprintf(stderr, "vdev_imu: SAFE LOCKOUT (%s)\n", vdev_lock_str(reason));
    }
}

static void clear_stats(void)                /* call with g_lock held */
{
    g_regs.irq_count = g_regs.overrun_count = g_regs.samples_dropped = 0;
    g_regs.jitter_min_ns = INT64_MAX;
    g_regs.jitter_max_ns = 0;
    g_regs.jitter_avg_ns = 0;
    g_jit_sum_ns = 0;
    g_jit_n = 0;
}

static void arm_timer(timer_t tid, uint32_t period_us)
{
    struct itimerspec it;
    it.it_value.tv_sec     = 0;
    it.it_value.tv_nsec    = (long)period_us * 1000;
    it.it_interval         = it.it_value;
    timer_settime(tid, 0, &it, NULL);
}

/* Synthetic but physically plausible IMU: slow sway + vibration + noise */
static void synth_sample(vdev_sample_t *s, uint64_t seq, uint64_t t_ns)
{
    double t = (double)t_ns * 1e-9;
    double n = ((rand() % 2001) - 1000) / 1000.0;   /* [-1,1] */

    s->seq  = seq;
    s->t_ns = t_ns;
    s->ax = (int32_t)(150.0 * sin(2 * M_PI * 0.5 * t) + 20.0 * sin(2 * M_PI * 25 * t) + 5 * n);
    s->ay = (int32_t)(100.0 * cos(2 * M_PI * 0.3 * t) + 5 * n);
    s->az = (int32_t)(1000.0 + 15.0 * sin(2 * M_PI * 25 * t) + 5 * n);
    s->gx = (int32_t)(2000.0 * cos(2 * M_PI * 0.5 * t) + 50 * n);
    s->gy = (int32_t)(1200.0 * sin(2 * M_PI * 0.3 * t) + 50 * n);
    s->gz = (int32_t)(50 * n);
}

/* ------------------------------------------------------------------ */
/* Real-time sampler thread                                             */

static void *sampler_thread(void *arg)
{
    (void)arg;
    int chid = ChannelCreate(0);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid == -1 || coid == -1) {
        perror("sampler: channel");
        exit(EXIT_FAILURE);
    }

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, (int)g_regs.sampler_prio, PULSE_CODE_TICK, 0);

    timer_t tid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &tid) == -1) {
        perror("sampler: timer_create");
        exit(EXIT_FAILURE);
    }
    arm_timer(tid, g_regs.sample_period_us);

    uint64_t prev = ClockCycles();
    int first = 1;

    for (;;) {
        struct _pulse p;
        if (MsgReceivePulse(chid, &p, sizeof p, NULL) == -1)
            continue;
        if (p.code != PULSE_CODE_TICK)
            continue;

        uint64_t now_c = ClockCycles();
        uint64_t tns   = now_ns();

        pthread_mutex_lock(&g_lock);

        if (g_period_dirty) {
            arm_timer(tid, g_regs.sample_period_us);
            g_period_dirty = 0;
            first = 1;
        }

        int64_t period_ns = (int64_t)g_regs.sample_period_us * 1000;
        if (!first) {
            int64_t dt  = (int64_t)cyc_to_ns(now_c - prev);
            int64_t jit = dt - period_ns;
            if (jit < 0) jit = -jit;
            if (jit < g_regs.jitter_min_ns) g_regs.jitter_min_ns = jit;
            if (jit > g_regs.jitter_max_ns) g_regs.jitter_max_ns = jit;
            g_jit_sum_ns += jit;
            g_jit_n++;
            g_regs.jitter_avg_ns = g_jit_sum_ns / (int64_t)g_jit_n;
            if (jit > period_ns / 2)
                g_regs.overrun_count++;
        }
        first = 0;
        prev = now_c;
        g_regs.irq_count++;

        /* Watchdog supervision */
        if ((g_regs.status & ST_WD_ARMED) &&
            tns - g_last_kick_ns > (uint64_t)g_regs.wd_timeout_ms * 1000000ull)
            trip_lockout(LOCK_WD_TIMEOUT);

        /* Produce output only when enabled and not locked out */
        if ((g_regs.ctrl & CTRL_ENABLE) && !(g_regs.status & ST_SAFE_LOCKOUT)) {
            vdev_sample_t *s = &g_ring[g_head % RING_N];
            synth_sample(s, g_head, tns);
            if (g_spike_pending) {
                s->ax = (int32_t)g_regs.threshold_mg * 2;   /* simulated impact */
                g_spike_pending = 0;
            }
            g_head++;
            g_regs.status |= ST_RUNNING;

            int32_t m = abs(s->ax);
            if (abs(s->ay) > m) m = abs(s->ay);
            if (abs(s->az - 1000) > m) m = abs(s->az - 1000);
            if ((uint32_t)m > g_regs.threshold_mg)
                trip_lockout(LOCK_THRESHOLD);
        } else {
            g_regs.status &= ~ST_RUNNING;
        }

        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Resource manager handlers                                            */

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    static vdev_sample_t out[READ_BATCH_MAX];  /* single dispatch thread */
    int st;

    if ((st = iofunc_read_verify(ctp, msg, ocb, NULL)) != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;

    size_t max = _IO_READ_GET_NBYTES(msg) / sizeof(vdev_sample_t);
    if (max > READ_BATCH_MAX) max = READ_BATCH_MAX;

    size_t n = 0;
    pthread_mutex_lock(&g_lock);
    uint64_t cur = (uint64_t)ocb->offset;          /* per-client cursor */
    if (cur == 0 && g_head > RING_N)               /* fresh open: start at oldest
                                                      retained sample, not a "drop" */
        cur = g_head - RING_N;
    if (g_head > RING_N && cur < g_head - RING_N) {
        g_regs.samples_dropped += (g_head - RING_N) - cur;
        cur = g_head - RING_N;
    }
    if (!(g_regs.status & ST_SAFE_LOCKOUT)) {
        while (cur < g_head && n < max)
            out[n++] = g_ring[cur++ % RING_N];
    }
    ocb->offset = (off_t)cur;
    pthread_mutex_unlock(&g_lock);

    _IO_SET_READ_NBYTES(ctp, n * sizeof(vdev_sample_t));
    if (n == 0)
        return _RESMGR_NPARTS(0);              /* no data: same pattern as QNX read sample */
    return _RESMGR_PTR(ctp, out, n * sizeof(vdev_sample_t));
}

static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != _RESMGR_DEFAULT)
        return st;

    void *data   = _DEVCTL_DATA(msg->i);
    int   nbytes = 0;
    int   err    = EOK;

    /* Reject short payloads before dereferencing them. QNX docs say msg->i.nbytes
     * is unreliable for this, so use the kernel-reported message length. */
    switch (msg->i.dcmd) {
    case DCMD_VDEV_SET_CTRL:
    case DCMD_VDEV_SET_PERIOD:
    case DCMD_VDEV_SET_THRESHOLD:
        if (ctp->info.msglen < (int)(sizeof(msg->i) + sizeof(uint32_t)))
            return EBADMSG;
        break;
    default:
        break;
    }

    pthread_mutex_lock(&g_lock);
    switch (msg->i.dcmd) {
    case DCMD_VDEV_GET_REGS:
        memcpy(data, &g_regs, sizeof g_regs);
        nbytes = sizeof g_regs;
        break;

    case DCMD_VDEV_SET_CTRL: {
        uint32_t v = *(uint32_t *)data;
        if (v & CTRL_WD_ARM) {
            if (g_wd_owner && g_wd_owner != ocb) { err = EBUSY; break; }
            g_wd_owner = ocb;
            g_last_kick_ns = now_ns();
            g_regs.status |= ST_WD_ARMED;
        } else if (g_wd_owner == ocb) {         /* clean disarm */
            g_wd_owner = NULL;
            g_regs.status &= ~ST_WD_ARMED;
        }
        g_regs.ctrl = v;
        break;
    }
    case DCMD_VDEV_SET_PERIOD: {
        uint32_t v = *(uint32_t *)data;
        if (v < 100 || v > 1000000) { err = EINVAL; break; }
        g_regs.sample_period_us = v;
        g_period_dirty = 1;
        break;
    }
    case DCMD_VDEV_SET_THRESHOLD:
        g_regs.threshold_mg = *(uint32_t *)data;
        break;

    case DCMD_VDEV_KICK:
        if (g_wd_owner != ocb) { err = EPERM; break; }
        g_last_kick_ns = now_ns();
        break;

    case DCMD_VDEV_RESET:
        g_regs.status &= ~ST_SAFE_LOCKOUT;
        g_regs.lockout_reason = LOCK_NONE;
        g_last_kick_ns = now_ns();
        fprintf(stderr, "vdev_imu: lockout cleared\n");
        break;

    case DCMD_VDEV_CLEAR_STATS:
        clear_stats();
        break;

    case DCMD_VDEV_INJECT_SPIKE:
        g_spike_pending = 1;
        break;

    default:
        err = ENOSYS;
    }
    pthread_mutex_unlock(&g_lock);

    if (err != EOK)
        return err;

    memset(&msg->o, 0, sizeof msg->o);
    msg->o.ret_val = 0;
    msg->o.nbytes  = nbytes;
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + nbytes);
}

/* Called when a client closes its fd OR when the kernel cleans up a
 * crashed/killed client. This is how we detect client death. */
static int io_close_ocb(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *ocb)
{
    pthread_mutex_lock(&g_lock);
    if (g_wd_owner == ocb) {
        g_wd_owner = NULL;
        g_regs.status &= ~ST_WD_ARMED;
        trip_lockout(LOCK_CLIENT_GONE);
    }
    pthread_mutex_unlock(&g_lock);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    int opt;

    memset(&g_regs, 0, sizeof g_regs);
    g_regs.sample_period_us = 1000;
    g_regs.threshold_mg     = 1500;
    g_regs.wd_timeout_ms    = 200;
    g_regs.sampler_prio     = 60;
    g_regs.ctrl             = CTRL_ENABLE;

    while ((opt = getopt(argc, argv, "t:p:T:w:")) != -1) {
        switch (opt) {
        case 't': g_regs.sample_period_us = (uint32_t)atoi(optarg); break;
        case 'p': g_regs.sampler_prio     = (uint32_t)atoi(optarg); break;
        case 'T': g_regs.threshold_mg     = (uint32_t)atoi(optarg); break;
        case 'w': g_regs.wd_timeout_ms    = (uint32_t)atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-t period_us] [-p prio] [-T thresh_mg] [-w wd_ms]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }

    if (g_regs.sample_period_us < 100 || g_regs.sample_period_us > 1000000 ||
        g_regs.sampler_prio < 1 || g_regs.sampler_prio > 254 ||
        g_regs.wd_timeout_ms == 0) {
        fprintf(stderr, "vdev_imu: invalid option value "
                        "(period 100..1000000 us, prio 1..254, wd > 0)\n");
        return EXIT_FAILURE;
    }

    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&g_lock, &ma);

    g_cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    clear_stats();
    g_regs.boot_count_hint = now_ns();
    srand((unsigned)g_regs.boot_count_hint);

    struct _clockperiod cp;
    if (ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0) == 0)
        printf("vdev_imu: system tick = %lu ns\n", (unsigned long)cp.nsec);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { perror("dispatch_create"); return EXIT_FAILURE; }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max   = 1;
    rattr.msg_max_size = 4096;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &g_connect_funcs,
                     _RESMGR_IO_NFUNCS, &g_io_funcs);
    g_io_funcs.read      = io_read;
    g_io_funcs.read64    = io_read;        /* QNX 8.0 read sample registers both */
    g_io_funcs.devctl    = io_devctl;
    g_io_funcs.close_ocb = io_close_ocb;

    iofunc_attr_init(&g_attr, S_IFCHR | 0666, NULL, NULL);

    if (resmgr_attach(dpp, &rattr, VDEV_PATH, _FTYPE_ANY, 0,
                      &g_connect_funcs, &g_io_funcs, &g_attr) == -1) {
        perror("resmgr_attach (run as root?)");
        return EXIT_FAILURE;
    }

    /* Real-time sampler thread at explicit SCHED_FIFO priority */
    pthread_attr_t ta;
    struct sched_param sp = { .sched_priority = (int)g_regs.sampler_prio };
    pthread_attr_init(&ta);
    pthread_attr_setinheritsched(&ta, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&ta, SCHED_FIFO);
    pthread_attr_setschedparam(&ta, &sp);
    pthread_t tid;
    if (pthread_create(&tid, &ta, sampler_thread, NULL) != EOK) {
        perror("pthread_create sampler");
        return EXIT_FAILURE;
    }

    printf("vdev_imu: %s up, period=%uus prio=%u threshold=%umg wd=%ums\n",
           VDEV_PATH, g_regs.sample_period_us, g_regs.sampler_prio,
           g_regs.threshold_mg, g_regs.wd_timeout_ms);
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            perror("dispatch_block");
            return EXIT_FAILURE;
        }
        dispatch_handler(ctp);
    }
}
