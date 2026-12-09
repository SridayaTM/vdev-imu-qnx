# Setup — from zero to running on QNX 8.0 (QEMU)

> Exact menu names and package names can change. If a step doesn't match what you see, follow the
> official QNX Everywhere / QNX 8.0 Quick Start instructions and note the difference here.

## 0. Host machine
- Recommended: **Ubuntu 22.04/24.04** (native or WSL2 on Windows). QNX SDP 8.0 also runs on Windows hosts,
  but QEMU + scripts are simplest on Linux.
- ~15 GB free disk, 8 GB RAM.

## 1. Get QNX SDP 8.0 (free, non-commercial)
1. Create a myQNX account at qnx.com.
2. Request the free **QNX Everywhere** non-commercial licence (linked from https://qnx.devpost.com/).
3. Install **QNX Software Center**, sign in, and install **QNX SDP 8.0**.
4. Take the free QNX training course on resource managers if anyone on the team is new to QNX (optional, ~1 h).

## 2. Toolchain environment
```sh
source ~/qnx800/qnxsdp-env.sh   # adjust to your install path
qcc -V                          # should list gcc_ntox86_64 and gcc_ntoaarch64le
```

## 3. Boot the QNX 8.0 QEMU target
Use the **QNX 8.0 Quick Start target image for QEMU (x86_64)** from the QNX Software Center / QNX Everywhere.
Follow its README to start it. You need:
- A shell on the target (console or `ssh root@<ip>`).
- The target's IP address (`ifconfig` on the target).
- A way to copy files (`scp` from host, or a shared folder).

Write the exact commands you used here so the README can quote them:
```
# QEMU launch command we used:
# Target IP:
# Login:
```

## 4. Build
```sh
cd vdev-imu
make            # builds bin/vdev_imu bin/imu_monitor bin/safety_client bin/fault_injector
```
Compile errors? → `TROUBLESHOOTING.md`.

## 5. Deploy
```sh
make deploy TARGET=<target-ip>   # scp to /tmp on the target
```
or copy `bin/*` and `scripts/run_supervised.sh` manually.

## 6. Run (on the target, as root, in /tmp)
Open 3 terminals (3 ssh sessions is easiest):
```sh
# T1 – driver under supervisor
cd /tmp && chmod +x run_supervised.sh && ./run_supervised.sh -t 1000 -p 60
# T2 – live telemetry
cd /tmp && ./imu_monitor -c
# T3 – simulated motor controller
cd /tmp && ./safety_client
```
A 4th terminal runs `./fault_injector ...` for the tests.

`ls /dev/vdev_imu0` must exist once the driver starts. `pidin | grep vdev` shows it and its threads/priorities.
