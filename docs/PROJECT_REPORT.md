# vdev_imu: Self-Supervising Real-Time Sensor Driver for QNX 8.0

QNX Global Hackathon, category: Low-level Software.
Platform: QNX SDP 8.0, QNX 8.0 Quick Start image on QEMU (x86_64). Toolchain: `qcc -Vgcc_ntox86_64`. License: MIT.

## 1. Problem
In robots, drones and medical devices, a sensor driver that stalls, or a control program that hangs while
reading it, can leave actuators running on stale data. The failure is silent. A design needs to (a) notice it
quickly, (b) force a safe state, and (c) recover without rebooting the whole system.

## 2. What we built
`/dev/vdev_imu0` is a user-space QNX resource manager that behaves like an IMU controller.

- **Register file** over `devctl()`: control, status, lockout reason, sample period, threshold, watchdog timeout, jitter and overrun counters.
- **Sample stream** over `read()`: a 1024-entry ring buffer, one cursor per open file.
- **Real-time sampler:** a `SCHED_FIFO` thread (default priority 60) woken by kernel timer pulses. Each tick it measures period jitter with `ClockCycles()` and counts overruns.
- **Safety supervisor** with three lockout triggers: watchdog timeout, client death (`io_close_ocb`), acceleration over threshold. In lockout, reads return no data until `DCMD_VDEV_RESET`.
- **Supervisor script** restarts the driver if it dies. Clients reconnect on their own.
- **Tools:** `imu_monitor` (live view), `safety_client` (simulated motor controller), `fault_injector` (stall, crash, spike, reset, period, CPU stress).

The samples are synthetic (slow sway, vibration, noise). The hardware-access layer is one function,
`synth_sample()`, which can be replaced by a real I2C IMU read without changing the supervisor logic.

## 3. Why QNX
| Property | How we use it |
|---|---|
| Drivers run in user space | A driver crash does not take the system down. `run_supervised.sh` restarts it. |
| Kernel tells the server when a client dies | `io_close_ocb` fires on close or crash, so lockout is immediate. |
| Priority-based scheduling | Sampler at priority 60 runs ahead of CPU load at priority 10. |
| Priority-inheritance mutexes | Low-priority handlers sharing state with the sampler cannot block it. |
| Timer pulses and cycle counter | `timer_create` + `MsgReceivePulse` + `ClockCycles` for jitter measurement. |

Exact API-to-file mapping is in the README table "Where QNX is used".

## 4. Design
See `docs/ARCHITECTURE.md` for the thread diagram and state machine.

- Shared state (`g_regs`, ring buffer) is protected by one mutex with `PTHREAD_PRIO_INHERIT`.
- Only one client may own the watchdog. Others get `EBUSY`.
- Lockout reason is latched: the first trigger is recorded until reset.
- Driver restart changes `boot_count_hint`, so the monitor can report a restart.

## 5. Test method
Six tests, listed in `docs/TEST_PLAN.md`: normal run, CPU stress at sampler priority 60, the same stress at
priority 5, threshold trip, client crash, client hang, driver crash. Each test records pass/fail and the
numbers seen in the monitor.

QEMU is not a real-time host. We therefore do not claim absolute microsecond figures. The claim is the
**contrast** between sampler priority 60 and priority 5 under the same load.

## 6. Results
**PENDING: no test has been run yet.** Fill from `docs/TEST_RESULTS.md` after the QEMU run.

| Test | Result | Numbers |
|---|---|---|
| Normal run | TBD | TBD |
| Stress, sampler prio 60 | TBD | overruns = TBD, max jitter = TBD us |
| Stress, sampler prio 5 | TBD | overruns = TBD, max jitter = TBD us |
| Threshold trip | TBD | TBD |
| Client crash | TBD | TBD |
| Client hang | TBD | TBD |
| Driver crash and recovery | TBD | recovery time = TBD |

## 7. Limitations
- Synthetic sensor data, no physical hardware.
- QEMU timing includes host noise. Timer resolution is bounded by the QNX system tick (printed at driver start).
- The supervisor is a shell loop. A production system would use QNX High Availability Manager.

## 8. Next steps
Real I2C IMU backend (for example MPU-6050 on a Raspberry Pi running QNX), HAM-based restart, and a small
anomaly detector on the sample stream.
