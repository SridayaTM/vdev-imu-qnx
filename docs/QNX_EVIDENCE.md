# Evidence of genuine QNX 8.0 use

The hackathon requires us to identify the files, functions, output and demo that show real QNX use.
Line numbers refer to `driver/vdev_imu.c` as committed in this repo. **If you edit it, re-check them**
(`grep -n "<api>" driver/vdev_imu.c`).

## 1. QNX APIs in the code

| QNX feature | API | File : line | Function |
|---|---|---|---|
| Resource manager setup | `dispatch_create` | `driver/vdev_imu.c:395` | `main()` |
| | `iofunc_func_init`, `iofunc_attr_init` | `:403`, `:410` | `main()` |
| | `resmgr_attach` → `/dev/vdev_imu0` | `:412` | `main()` |
| | `dispatch_block` / `dispatch_handler` loop | `:438`, `:442` | `main()` |
| `read()` handler | `iofunc_read_verify`, `_IO_SET_READ_NBYTES` | `:214`, `:239` | `io_read()` |
| `devctl()` register interface | `iofunc_devctl_default`, `__DIOF/__DIOT/__DION` | `:247`, `include/vdev_imu.h` | `io_devctl()` |
| Message length validation | `ctp->info.msglen` | `:261` | `io_devctl()` |
| Client-death detection | `close_ocb` handler, `iofunc_close_ocb_default` | `:336`, `:345` | `io_close_ocb()` |
| Kernel channel for pulses | `ChannelCreate`, `ConnectAttach(_NTO_SIDE_CHANNEL)` | `:121`, `:122` | `sampler_thread()` |
| Periodic timer pulse | `SIGEV_PULSE_INIT`, `timer_create`, `timer_settime` | `:129`, `:132`, `:96` | `sampler_thread()`, `arm_timer()` |
| Pulse wait | `MsgReceivePulse` | `:143` | `sampler_thread()` |
| Cycle-accurate timing | `ClockCycles`, `SYSPAGE_ENTRY(qtime)->cycles_per_sec` | `:138`, `:148`, `:386` | `sampler_thread()`, `main()` |
| System tick | `ClockPeriod` | `:392` | `main()` |
| Real-time priority | `SCHED_FIFO`, explicit sched params | `:423` | `main()` |
| Priority inheritance | `PTHREAD_PRIO_INHERIT` mutex | `:383` | `main()` |
| Hardware-access layer | (replace with I2C read) | `:100` | `synth_sample()` |

Tools using the device: `tools/imu_monitor.c`, `tools/safety_client.c`, `tools/fault_injector.c`, `tools/imu_regs.c` (all `open`/`read`/`devctl` on `/dev/vdev_imu0`).

## 2. Output captured on the QNX target
`scripts/collect_evidence.sh`, run as root on the QNX 8.0 QEMU image, writes these files to `evidence_<date>/` (copy the folder into `evidence/` to keep a run):

| File | Shows |
|---|---|
| `environment.txt` | `uname -a` + `pidin info` → really QNX 8.0 |
| `t1_devnode.txt` | `/dev/vdev_imu0` exists in the QNX path space |
| `t1_pidin_threads.txt` | driver threads, sampler at priority 60 |
| `driver_p60.log` | driver start line incl. system tick |
| `t2_stress_p60.txt` / `t2b_stress_p5.txt` | overruns and jitter, priority 60 vs 5 under same load |
| `t3_threshold.txt` | `lockout_reason=THRESHOLD_TRIP` |
| `t4_client_crash.txt` | `lockout_reason=CLIENT_GONE` after `kill -9` of client |
| `t5_client_hang.txt` | `lockout_reason=WATCHDOG_TIMEOUT` |
| `t6_before.txt` / `t6_after.txt`, `t6_supervisor.log`, `t6_client.log` | driver killed, new instance (`driver_start_ns` changed), client reconnected |
| `summary.txt` | PASS/FAIL per test |

