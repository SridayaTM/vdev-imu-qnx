# Build with the QNX SDP 8.0 toolchain (source qnxsdp-env.sh first).
# Default target: x86_64 QEMU image. For Raspberry Pi: make VARIANT=gcc_ntoaarch64le
QCC     ?= qcc
VARIANT ?= gcc_ntox86_64
CFLAGS  := -V$(VARIANT) -Wall -O2 -Iinclude
LDLIBS  := -lm

BINS := bin/vdev_imu bin/imu_monitor bin/safety_client bin/fault_injector bin/imu_regs

all: $(BINS)

bin:
	mkdir -p bin

bin/vdev_imu: driver/vdev_imu.c include/vdev_imu.h | bin
	$(QCC) $(CFLAGS) -o $@ $< $(LDLIBS)

bin/%: tools/%.c include/vdev_imu.h | bin
	$(QCC) $(CFLAGS) -o $@ $< $(LDLIBS)

# Copy binaries + supervisor script to the QEMU target (set TARGET=ip)
TARGET ?= 192.168.122.2
deploy: all
	scp $(BINS) scripts/run_supervised.sh scripts/collect_evidence.sh root@$(TARGET):/tmp/

clean:
	rm -rf bin

.PHONY: all clean deploy
