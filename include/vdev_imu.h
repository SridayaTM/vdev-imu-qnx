/*
 * vdev_imu.h - shared interface for /dev/vdev_imu0
 * Deterministic Virtual IMU & Safety-Supervisor Driver (QNX SDP 8.0)
 */
#ifndef VDEV_IMU_H
#define VDEV_IMU_H

#include <stdint.h>
#include <devctl.h>

#define VDEV_PATH "/dev/vdev_imu0"

/* One IMU sample. Accel in milli-g, gyro in milli-deg/s. */
typedef struct {
    uint64_t seq;
    uint64_t t_ns;          /* driver monotonic time at sample */
    int32_t  ax, ay, az;
    int32_t  gx, gy, gz;
} vdev_sample_t;

/* "Hardware" register file */
typedef struct {
    uint32_t ctrl;              /* CTRL_* bits */
    uint32_t status;            /* ST_* bits */
    uint32_t lockout_reason;    /* LOCK_* */
    uint32_t sample_period_us;
    uint32_t threshold_mg;      /* |accel| above this -> safe lockout */
    uint32_t wd_timeout_ms;     /* heartbeat timeout */
    uint32_t sampler_prio;
    uint32_t _pad;
    uint64_t irq_count;         /* timer pulses received */
    uint64_t overrun_count;     /* ticks with |jitter| > period/2 */
    uint64_t samples_dropped;   /* reader fell behind ring buffer */
    int64_t  jitter_min_ns;
    int64_t  jitter_max_ns;
    int64_t  jitter_avg_ns;     /* mean |jitter| since last clear */
    uint64_t boot_count_hint;   /* driver start time (ns), changes on restart */
} vdev_regs_t;

/* CTRL bits */
#define CTRL_ENABLE   0x1u      /* sampling on */
#define CTRL_WD_ARM   0x2u      /* caller becomes watchdog owner */

/* STATUS bits */
#define ST_RUNNING      0x1u
#define ST_SAFE_LOCKOUT 0x2u
#define ST_WD_ARMED     0x4u

/* Lockout reasons */
#define LOCK_NONE         0
#define LOCK_WD_TIMEOUT   1     /* client stopped kicking */
#define LOCK_CLIENT_GONE  2     /* watchdog owner closed/crashed */
#define LOCK_THRESHOLD    3     /* accel over threshold */

/* devctl commands */
#define DCMD_VDEV_GET_REGS      __DIOF(_DCMD_MISC, 0x01, vdev_regs_t)
#define DCMD_VDEV_SET_CTRL      __DIOT(_DCMD_MISC, 0x02, uint32_t)
#define DCMD_VDEV_SET_PERIOD    __DIOT(_DCMD_MISC, 0x03, uint32_t)
#define DCMD_VDEV_SET_THRESHOLD __DIOT(_DCMD_MISC, 0x04, uint32_t)
#define DCMD_VDEV_KICK          __DION(_DCMD_MISC, 0x05)
#define DCMD_VDEV_RESET         __DION(_DCMD_MISC, 0x06)   /* clear lockout */
#define DCMD_VDEV_CLEAR_STATS   __DION(_DCMD_MISC, 0x07)
#define DCMD_VDEV_INJECT_SPIKE  __DION(_DCMD_MISC, 0x08)   /* fault injection */

static inline const char *vdev_lock_str(uint32_t r)
{
    switch (r) {
    case LOCK_WD_TIMEOUT:  return "WATCHDOG_TIMEOUT";
    case LOCK_CLIENT_GONE: return "CLIENT_GONE";
    case LOCK_THRESHOLD:   return "THRESHOLD_TRIP";
    default:               return "none";
    }
}

#endif
