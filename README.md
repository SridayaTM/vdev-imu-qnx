# vdev_imu — Deterministic Virtual IMU & Safety-Supervisor Driver for QNX 8.0

![vdev_imu](media/cover.png)

**QNX API map:** [`docs/QNX_EVIDENCE.md`](docs/QNX_EVIDENCE.md)

**Category:** Low-level Software · **QNX version:** QNX SDP 8.0 · **Target:** QNX 8.0 Quick Start image on QEMU (x86_64) · **Toolchain:** `qcc` (`-Vgcc_ntox86_64`)

`/dev/vdev_imu0` is a user-space QNX resource manager that behaves like a real sensor controller:
a register file over `devctl()`, a sample ring buffer over `read()`, a hard-real-time sampler
driven by kernel timer pulses with built-in jitter telemetry, and a **safety supervisor** that
forces a safe state when its client hangs, crashes or sees dangerous data.

It is a reference pattern for safety-critical sensor drivers (robots, drones, medical pumps):
the hardware-access layer is a single function (`synth_sample()`), so the same driver can be
pointed at a real I2C IMU without changing the supervisor logic.

![Architecture](media/architecture.png)

## Why QNX
- **Drivers run in user space.** If the driver crashes, QNX keeps running; the supervisor restarts it and clients reconnect. No reboot.
- **Client death is detected by the kernel.** When a client dies, QNX closes its file descriptors, which calls our `io_close_ocb` handler → instant safe lockout.
- **Priority-based real-time scheduling.** The sampler thread runs at `SCHED_FIFO` priority 60, so low-priority CPU load cannot delay it.

## Where QNX is used (for judges)
| QNX feature | File / function |
|---|---|
| Resource manager (`resmgr_attach`, `dispatch_*`, `iofunc_*`) | `driver/vdev_imu.c` → `main()` |
| `read` handler with per-client cursor (`iofunc_read_verify`, `_IO_SET_READ_NBYTES`) | `io_read()` |
| `devctl` register interface (`__DIOF/__DIOT/__DION`, `iofunc_devctl_default`) | `io_devctl()`, `include/vdev_imu.h` |
| Client-death detection (`io_close_ocb`) | `io_close_ocb()` |
| Timer pulses (`ChannelCreate`, `ConnectAttach`, `SIGEV_PULSE_INIT`, `timer_create`, `MsgReceivePulse`) | `sampler_thread()` |
| Cycle-accurate timing (`ClockCycles`, `SYSPAGE_ENTRY(qtime)->cycles_per_sec`, `ClockPeriod`) | `sampler_thread()`, `main()` |
| Real-time priorities (`SCHED_FIFO`, explicit sched params) | `main()`, `tools/fault_injector.c` |
| Priority-inheritance mutex (`PTHREAD_PRIO_INHERIT`) so low-priority handlers cannot block the sampler | `main()`, `g_lock` |

## Registers (`DCMD_VDEV_GET_REGS`)
`CTRL`, `STATUS` (RUNNING / SAFE_LOCKOUT / WD_ARMED), `LOCKOUT_REASON`, `SAMPLE_PERIOD_US`,
`THRESHOLD_MG`, `WD_TIMEOUT_MS`, `IRQ_COUNT`, `OVERRUN_COUNT`, `SAMPLES_DROPPED`, `JITTER_MIN/AVG/MAX`.

## Safety lockout triggers
1. **Watchdog timeout** — the owning client stops calling `DCMD_VDEV_KICK` for `wd_timeout_ms`.
2. **Client gone** — the owning client closes or crashes (`io_close_ocb`).
3. **Threshold trip** — acceleration above `THRESHOLD_MG`.

In lockout, output stops (reads return no data) until `DCMD_VDEV_RESET`.

## Build
```sh
source ~/qnx800/qnxsdp-env.sh      # path to your SDP install
make                               # -> bin/
make deploy TARGET=<qemu-ip>       # or copy bin/* to the target any way you like
```

## Run (on the QNX target, as root)
```sh
cd /tmp
./run_supervised.sh -t 1000 -p 60 &   # driver under supervisor
./imu_monitor -c                      # terminal 2: live telemetry
./safety_client                       # terminal 3: simulated motor controller
```
Driver options: `-t period_us` (default 1000) · `-p sampler_prio` (60) · `-T threshold_mg` (1500) · `-w wd_ms` (200)

## Run all tests automatically (writes evidence logs)
```sh
./collect_evidence.sh      # ~2 min; output in evidence_<date>/summary.txt (PASS/FAIL per test)
./imu_regs                 # one-shot register dump (key=value)
```

## Demo script
1. **Normal:** monitor shows RUN, jitter stats; client prints `MOTOR ON`.
2. **CPU stress:** `./fault_injector stress 4 10 20` → jitter stays bounded (sampler prio 60 > load prio 10).
   Contrast: restart driver with `-p 5`, repeat → overruns climb.
3. **Threshold:** `./fault_injector spike` → `SAFE LOCKOUT (THRESHOLD_TRIP)`, motor OFF. `./fault_injector reset`.
4. **Client crash:** `slay -9 safety_client` → instant `CLIENT_GONE` lockout (kernel closes its fd). `./fault_injector reset`, restart the client.
5. **Client hang:** stop `safety_client`, `./fault_injector reset`, then `./fault_injector stall` → `WATCHDOG_TIMEOUT` lockout. Ctrl-C, reset.
6. **Driver crash:** `slay -9 vdev_imu` (or `kill -9 <pid>`) → supervisor restarts it, monitor and client reconnect. QNX never reboots.

## Notes / limits
- QEMU is not a real-time host: absolute jitter numbers include host noise. The meaningful
  result is the *contrast* between high and low sampler priority under the same load.
- Timer resolution is bounded by the system tick (printed at startup). Default period is 1 ms.
- Samples are synthetic (sway + vibration + noise). `synth_sample()` is the hardware-access point to replace with a real I2C IMU read.

## Documentation
`docs/PROJECT_REPORT.md` (report) · `docs/QNX_EVIDENCE.md` (QNX API → file:line) · `docs/tutorial/CODELAB.md` (step-by-step tutorial) · `docs/ARCHITECTURE.md` (design) · `docs/SETUP.md` (install and run) · `docs/TEST_PLAN.md` and `docs/TEST_RESULTS.md` (tests) · `docs/TROUBLESHOOTING.md`.

## License
MIT — see `LICENSE`.
