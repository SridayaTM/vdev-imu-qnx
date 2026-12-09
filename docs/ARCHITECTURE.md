# Architecture

```
        ┌──────────────── vdev_imu (one process, user space) ─────────────────┐
        │                                                                      │
 timer  │  sampler thread (SCHED_FIFO prio 60)        dispatch thread          │
 pulse ─┼─▶ MsgReceivePulse()                         dispatch_block()        │
 every  │   ClockCycles() → jitter min/avg/max        ├─ io_read   ◀── read()   │◀── clients
 1 ms   │   watchdog check                            ├─ io_devctl ◀── devctl() │    imu_monitor
        │   synth_sample() → ring buffer [1024]       └─ io_close_ocb ◀ close / │    safety_client
        │   threshold check                                 client death        │    fault_injector
        │            └──── shared state (g_regs, ring) under g_lock ────┘      │
        └──────────────────────────────────────────────────────────────────────┘
                     ▲ restarted by run_supervised.sh if it dies
```

## Threads
- **Main / dispatch thread:** `resmgr_attach()` creates `/dev/vdev_imu0`; `dispatch_block()`/`dispatch_handler()` loop serves client messages.
- **Sampler thread:** created with explicit `SCHED_FIFO` priority (`-p`, default 60). Owns a private channel; a POSIX
  timer (`timer_create(CLOCK_MONOTONIC)`) delivers a **pulse** every period. Each pulse it:
  1. stamps `ClockCycles()` and computes `|actual period − expected period|` = jitter;
  2. updates min/avg/max, counts **overruns** (jitter > period/2) and `IRQ_COUNT`;
  3. checks the **watchdog** (time since last kick > `wd_timeout_ms`);
  4. if enabled and not locked out, writes one sample to the ring and checks the **threshold**.

## Client interface
- `read()` returns whole `vdev_sample_t` records. Each open file has its own cursor (`ocb->offset` = next sequence
  number). If a reader falls >1024 samples behind, it skips ahead and `SAMPLES_DROPPED` increases.
  During lockout, reads return 0 bytes.
- `devctl()` commands (in `include/vdev_imu.h`): GET_REGS, SET_CTRL, SET_PERIOD, SET_THRESHOLD, KICK, RESET,
  CLEAR_STATS, INJECT_SPIKE.

## Safety state machine
```
 RUN ──(watchdog owner stops kicking)──────▶ SAFE_LOCKOUT [WATCHDOG_TIMEOUT]
 RUN ──(watchdog owner closes / crashes)───▶ SAFE_LOCKOUT [CLIENT_GONE]   (io_close_ocb)
 RUN ──(|accel| > THRESHOLD_MG)────────────▶ SAFE_LOCKOUT [THRESHOLD_TRIP]
 SAFE_LOCKOUT ──(DCMD_VDEV_RESET)──────────▶ RUN
```
- Only one client can own the watchdog (`SET_CTRL` with `CTRL_WD_ARM`); others get `EBUSY`.
- A clean disarm (`SET_CTRL` without `CTRL_WD_ARM`) releases ownership without lockout.

## Driver death & recovery
`run_supervised.sh` loops the driver. After `kill -9`, QNX removes `/dev/vdev_imu0`; clients' calls fail; they
close and re-open in a loop; the restarted driver re-creates the node; clients re-arm. `boot_count_hint` (start
time) changes, so the monitor prints "driver restarted".

## Hardware-access layer
`synth_sample()` is the only function that "touches hardware". Replace its body with an I2C read
(e.g. MPU-6050 on a Raspberry Pi) and nothing else changes.
