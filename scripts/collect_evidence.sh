#!/bin/sh
# collect_evidence.sh - run all demo tests automatically on the QNX target
# and save the raw output as evidence for the submission.
#
# Run as root, in the directory that holds the binaries (e.g. /tmp):
#   ./collect_evidence.sh
# Output: evidence_<date>/ with one log per test + summary.txt
# Copy that folder back to the repo (evidence/) and fill docs/TEST_RESULTS.md from it.
#
# Takes about 2 minutes. Do not run the driver or clients yourself while it runs.

STRESS_THREADS=${STRESS_THREADS:-8}
STRESS_SEC=${STRESS_SEC:-20}
OUT=evidence_$(date +%Y%m%d_%H%M%S)
mkdir -p "$OUT"

say()  { echo "$*" | tee -a "$OUT/summary.txt"; }
regs() { ./imu_regs > "$OUT/$1.txt" 2>&1; say "--- $1"; grep -E "state|lockout_reason|overrun|jitter_max|jitter_avg|irq_count" "$OUT/$1.txt" | tee -a "$OUT/summary.txt"; }
start_driver() { ./vdev_imu -p "$1" > "$OUT/driver_p$1.log" 2>&1 & DRV=$!; sleep 1; }
stop_driver()  { kill -9 $DRV 2>/dev/null; sleep 1; }
check() { if grep -q "$2" "$OUT/$1.txt"; then say "RESULT $1: PASS ($2)"; else say "RESULT $1: FAIL (expected $2)"; fi; }

for b in vdev_imu imu_regs safety_client fault_injector run_supervised.sh; do
    [ -x "./$b" ] || { echo "missing ./$b (copy bin/* and scripts/run_supervised.sh here, chmod +x)"; exit 1; }
done

say "=== vdev_imu evidence run $(date) ==="
{ uname -a; echo; pidin info; } > "$OUT/environment.txt" 2>&1
say "environment saved"

# ---------- Test 1: normal run ----------
start_driver 60
ls -l /dev/vdev_imu0 > "$OUT/t1_devnode.txt" 2>&1
pidin -p $DRV > "$OUT/t1_pidin_threads.txt" 2>&1
./safety_client > "$OUT/t1_client.log" 2>&1 & CL=$!
sleep 5
regs t1_normal
check t1_normal "state=RUN"
kill $CL 2>/dev/null; sleep 1
./fault_injector reset > /dev/null 2>&1

# ---------- Test 2: CPU stress, sampler prio 60 ----------
./fault_injector clear > /dev/null 2>&1
./fault_injector stress $STRESS_THREADS 10 $STRESS_SEC > "$OUT/t2_stress_p60.log" 2>&1
regs t2_stress_p60
stop_driver

# ---------- Test 2b: same stress, sampler prio 5 ----------
start_driver 5
./fault_injector clear > /dev/null 2>&1
./fault_injector stress $STRESS_THREADS 10 $STRESS_SEC > "$OUT/t2b_stress_p5.log" 2>&1
regs t2b_stress_p5
stop_driver
say "COMPARE overruns: p60=$(grep overrun_count $OUT/t2_stress_p60.txt) | p5=$(grep overrun_count $OUT/t2b_stress_p5.txt)"

# ---------- Test 3: threshold trip ----------
start_driver 60
./safety_client > "$OUT/t3_client.log" 2>&1 & CL=$!
sleep 2
./fault_injector spike > /dev/null 2>&1
sleep 1
regs t3_threshold
check t3_threshold "THRESHOLD_TRIP"
./fault_injector reset > /dev/null 2>&1
sleep 2

# ---------- Test 4: client crash (kill -9 the watchdog owner) ----------
kill -9 $CL 2>/dev/null
sleep 1
regs t4_client_crash
check t4_client_crash "CLIENT_GONE"
./fault_injector reset > /dev/null 2>&1

# ---------- Test 5: client hang ----------
./fault_injector stall > "$OUT/t5_stall.log" 2>&1 & ST=$!
sleep 3
regs t5_client_hang
check t5_client_hang "WATCHDOG_TIMEOUT"
kill $ST 2>/dev/null; sleep 1
./fault_injector reset > /dev/null 2>&1
stop_driver

# ---------- Test 6: driver crash + restart ----------
./run_supervised.sh -p 60 > "$OUT/t6_supervisor.log" 2>&1 & SUP=$!
sleep 2
./safety_client > "$OUT/t6_client.log" 2>&1 & CL=$!
sleep 2
regs t6_before
BEFORE=$(grep driver_start_ns "$OUT/t6_before.txt")
T0=$(date +%s)
slay -9 vdev_imu > /dev/null 2>&1 || kill -9 $(pidin -f an | awk '/vdev_imu/ {print $1}') 2>/dev/null
i=0
while [ $i -lt 30 ]; do
    sleep 1; i=$((i+1))
    ./imu_regs > "$OUT/t6_after.txt" 2>&1
    AFTER=$(grep driver_start_ns "$OUT/t6_after.txt")
    [ -n "$AFTER" ] && [ "$AFTER" != "$BEFORE" ] && break
done
T1=$(date +%s)
sleep 3
regs t6_after
if [ -n "$AFTER" ] && [ "$AFTER" != "$BEFORE" ]; then
    say "RESULT t6_driver_restart: PASS (new driver instance after <= $((T1-T0)) s)"
else
    say "RESULT t6_driver_restart: FAIL"
fi
grep -c "reconnected" "$OUT/t6_client.log" | sed 's/^/client reconnect messages: /' | tee -a "$OUT/summary.txt"
pidin -p "$(pidin -f an | awk '/vdev_imu/ {print $1; exit}')" mem > "$OUT/t6_mem.txt" 2>&1

# ---------- cleanup ----------
kill $CL 2>/dev/null
kill $SUP 2>/dev/null
sleep 1
slay vdev_imu > /dev/null 2>&1
say "=== done: see $OUT/ ==="
