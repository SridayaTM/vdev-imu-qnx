# Codelab: Build a self-supervising device driver on QNX 8.0

**Time:** ~60 min · **Level:** beginner to QNX, comfortable with C · **You need:** QNX SDP 8.0 (free via QNX Everywhere) and the QNX 8.0 Quick Start image in QEMU. No hardware.

By the end you will have a user-space driver at `/dev/vdev_imu0` that:
1. answers `read()` and `devctl()` like a real device,
2. samples on a precise kernel timer and measures its own jitter,
3. detects when a client hangs or crashes and forces a safe state,
4. survives being killed with `kill -9`.

Full source: https://github.com/SridayaTM/vdev-imu-qnx

---

## Step 0 — Set up and build
```sh
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/SridayaTM/vdev-imu-qnx && cd vdev-imu-qnx
make                                  # qcc -Vgcc_ntox86_64
make deploy TARGET=<qemu-ip>          # copies to /tmp on the target
```
On the target (as root): `cd /tmp && ./vdev_imu &` then `ls -l /dev/vdev_imu0`.

**Why this matters on QNX:** the driver is just a process. No kernel module, no reboot to load it.

---

## Step 1 — A minimal resource manager
A QNX resource manager registers a name in the path space and receives POSIX calls as messages.

```c
dispatch_t *dpp = dispatch_create();
iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
resmgr_attach(dpp, &rattr, "/dev/vdev_imu0", _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr);

dispatch_context_t *ctp = dispatch_context_alloc(dpp);
for (;;) { ctp = dispatch_block(ctp); dispatch_handler(ctp); }
```
`iofunc_func_init` fills in default handlers for everything (open, stat, close…). You override only what you need:
```c
io_funcs.read      = io_read;
io_funcs.devctl    = io_devctl;
io_funcs.close_ocb = io_close_ocb;
```
✅ **Check:** `ls -l /dev/vdev_imu0` shows a character device.

---

## Step 2 — Registers over `devctl()`
Define commands once in a shared header so the driver and every client agree:
```c
#define DCMD_VDEV_GET_REGS  __DIOF(_DCMD_MISC, 0x01, vdev_regs_t)  /* data From driver */
#define DCMD_VDEV_SET_CTRL  __DIOT(_DCMD_MISC, 0x02, uint32_t)     /* data To driver   */
#define DCMD_VDEV_KICK      __DION(_DCMD_MISC, 0x05)               /* No data          */
```
In the handler, let the default handle standard commands first, then serve yours and reply with the output:
```c
int st = iofunc_devctl_default(ctp, msg, ocb);
if (st != _RESMGR_DEFAULT) return st;
void *data = _DEVCTL_DATA(msg->i);
switch (msg->i.dcmd) {
case DCMD_VDEV_GET_REGS: memcpy(data, &g_regs, sizeof g_regs); nbytes = sizeof g_regs; break;
...
}
msg->o.ret_val = 0; msg->o.nbytes = nbytes;
return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o + nbytes);
```
**Tip:** validate input length with `ctp->info.msglen` before reading `data`.

✅ **Check:** `./imu_regs` prints `state=RUN` and the register values.

---

## Step 3 — Precise periodic sampling with pulses
Instead of `sleep()`, ask the kernel to send your thread a **pulse** (a tiny non-blocking message) every period:
```c
int chid = ChannelCreate(0);
int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
struct sigevent ev;
SIGEV_PULSE_INIT(&ev, coid, 60, PULSE_CODE_TICK, 0);   /* pulse delivered at priority 60 */
timer_t tid; timer_create(CLOCK_MONOTONIC, &ev, &tid);
/* timer_settime(...) with a 1 ms interval */
for (;;) {
    struct _pulse p;
    MsgReceivePulse(chid, &p, sizeof p, NULL);
    uint64_t now = ClockCycles();          /* CPU cycle counter */
    /* jitter = |(now - prev) converted to ns - period| */
}
```
Convert cycles to ns with `SYSPAGE_ENTRY(qtime)->cycles_per_sec`. Run this thread as `SCHED_FIFO` at priority 60 (`pthread_attr_setschedpolicy` + `PTHREAD_EXPLICIT_SCHED`).

**Pitfall — priority inversion:** the sampler shares state with the low-priority message handler. Use a mutex with `PTHREAD_PRIO_INHERIT` so a preempted low-priority holder is boosted and can't stall the sampler.

✅ **Check:** `./fault_injector stress 8 10 20` then `./imu_regs` → overruns stay low. Restart the driver with `-p 5` and repeat → overruns rise.

---

## Step 4 — Per-client streams with `read()`
Each `open()` gets its own OCB (open control block). Store each client's position in `ocb->offset`, so every reader gets its own cursor into a shared ring buffer:
```c
uint64_t cur = (uint64_t)ocb->offset;
while (cur < g_head && n < max) out[n++] = g_ring[cur++ % RING_N];
ocb->offset = cur;
_IO_SET_READ_NBYTES(ctp, n * sizeof *out);
return _RESMGR_PTR(ctp, out, n * sizeof *out);
```
✅ **Check:** run `imu_monitor` and `safety_client` together — both receive all samples.

---

## Step 5 — Safety supervision
**Watchdog:** a client arms it (`SET_CTRL` with `CTRL_WD_ARM`) and must send `DCMD_VDEV_KICK` regularly. The sampler checks the time since the last kick on every tick and trips `SAFE_LOCKOUT` if it's too old.

**Client death:** this is where QNX shines. When a process dies, the kernel closes its file descriptors, which calls your `close_ocb` handler — even for `kill -9`:
```c
static int io_close_ocb(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *ocb) {
    if (g_wd_owner == ocb) trip_lockout(LOCK_CLIENT_GONE);
    return iofunc_close_ocb_default(ctp, reserved, ocb);
}
```
✅ **Check:** start `safety_client`, then `slay -9 safety_client` → `./imu_regs` shows `lockout_reason=CLIENT_GONE`.

---

## Step 6 — Survive your own crash
Run the driver under a supervisor (`scripts/run_supervised.sh` restarts it in a loop), and make clients reopen the device when a call fails:
```sh
./run_supervised.sh -p 60 &
./safety_client &
slay -9 vdev_imu       # driver dies -> restarted -> client reconnects
```
✅ **Check:** the client prints `reconnected to restarted driver`; QNX keeps running. In production, use the QNX High Availability Manager instead of a shell loop.

---

## Run every check at once
```sh
./collect_evidence.sh      # ~2 min, writes evidence_<date>/summary.txt with PASS/FAIL per test
```

## What you learned
- QNX drivers are user-space processes built on message passing (resource managers).
- Pulses + `ClockCycles()` give precise, measurable timing; priorities and priority inheritance protect it.
- The kernel tells servers when clients die, which makes fail-safe designs simple.
- A crashed driver is a restart, not a reboot.

**Next:** replace `synth_sample()` with a real I2C read (e.g. MPU-6050 on a Raspberry Pi running QNX).
