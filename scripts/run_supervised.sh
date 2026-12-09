#!/bin/sh
# Keep the driver alive: if vdev_imu crashes or is killed (kill -9),
# restart it immediately. QNX keeps running; clients reconnect.
# Usage: ./run_supervised.sh [driver args...]
DRV=${DRV:-./vdev_imu}
while true; do
    echo "[supervisor] starting $DRV $*"
    $DRV "$@"
    echo "[supervisor] driver exited (status $?) -> restarting"
    sleep 0.2 2>/dev/null || sleep 1
done
