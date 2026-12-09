# Troubleshooting

## Compile
| Symptom | Fix |
|---|---|
| `incompatible pointer type` for `io_read`/`io_devctl`/`io_close_ocb` assignment | Change the handler's last parameter type to `RESMGR_OCB_T *ocb`, then cast: `iofunc_ocb_t *o = (iofunc_ocb_t *)ocb;` — or add `#define RESMGR_OCB_T iofunc_ocb_t` **before** `#include <sys/iofunc.h>` |
| `_IO_READ_GET_NBYTES` undeclared | Use `msg->i.nbytes` instead (the 8.0 docs sample uses the macro, so this is unlikely) |
| `read64` is not a member of `resmgr_io_funcs_t` | Delete the `g_io_funcs.read64 = io_read;` line |
| `info.msglen` not a member of `resmgr_context_t` | Use `ctp->info.msglen` from `struct _msg_info` in `<sys/neutrino.h>`; or delete the check block at the top of `io_devctl()` |
| `PTHREAD_PRIO_INHERIT` / `pthread_mutexattr_setprotocol` undeclared | Include `<pthread.h>` (already); if still missing, check `-D_QNX_SOURCE`; as a last resort remove the 4 mutexattr lines in `main()` and use `PTHREAD_MUTEX_INITIALIZER` (note the inversion risk in the writeup) |
| `_DCMD_MISC` undeclared | Use another class from `<devctl.h>` (e.g. `_DCMD_MIXER`) or define `#define _DCMD_MISC 0x0D00` only if the header lacks it; keep values identical in all programs (they share the header) |
| `M_PI` undeclared | Already guarded in driver; add `-D_QNX_SOURCE` to CFLAGS if other math macros are missing |
| `struct _clockperiod` / `ClockPeriod` problems | Delete those 3 lines in `main()` — they only print the tick |
| link error `sin`/`cos` | Ensure `-lm` is last on the command line (it is in Makefile) |
| `qcc: unknown variant` | Run `qcc -V` and use the listed x86_64 variant name |

## Runtime
| Symptom | Fix |
|---|---|
| `resmgr_attach: Operation not permitted` | Run as root |
| `/dev/vdev_imu0` missing | Driver not running or exited — check T1 output |
| `timer_create` fails (EINVAL/EPERM) | Try priority ≤ 63; check `errno`; as a fallback use `TimerCreate()`/`TimerSettime()` kernel calls; if events must be registered on this image, see QNX docs for `MsgRegisterEvent()` / `SIGEV_MAKE_UPDATEABLE` |
| pthread_create sampler fails | Priority too high for user → run as root or lower `-p` |
| Jitter huge even at prio 60 | Expected on QEMU at times (host noise). Close other host apps; enable KVM if available; the **contrast** 60 vs 5 is what matters |
| `fault_injector stall/crash: cannot arm watchdog: Device or resource busy` | `safety_client` owns the watchdog — stop it first |
| Monitor never shows samples | Check `CTRL_ENABLE`, check not in LOCKOUT, run `./fault_injector reset` |
| `sleep 0.2` error in script | Script falls back to `sleep 1` automatically |
| `slay` not found | `pidin | grep vdev_imu` → `kill -9 <pid>` |
