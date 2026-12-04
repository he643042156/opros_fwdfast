#!/bin/bash
# Build the portinfo_eth5 board variant against the patched 6.18.60 kernel.
#
# Repository-adapted version of the lab script (see build_portinfo.sh.lab-original).
# The sources are copied into a scratch tree that preserves the original
# ../portinfo/portinfo.c include relationship.
#
# Usage:
#   KDIR=<patched kernel> TOOLCHAIN=<PONWRT toolchain> ./build_portinfo.sh
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
B=${BUILD:-$HERE/build}
CROSS=${CROSS_COMPILE:-aarch64-openwrt-linux-musl-}

export PATH=$T/bin:$PATH
export STAGING_DIR=$T
export LC_ALL=C

mkdir -p "$B/portinfo" "$B/portinfo-board"
cp "$HERE/portinfo.c" "$B/portinfo/"
cp "$HERE/portinfo_eth5.c" "$B/portinfo-board/"
printf 'obj-m += portinfo_eth5.o\n' > "$B/portinfo-board/Makefile"

make -C "$K" M="$B/portinfo-board" ARCH=arm64 \
	CROSS_COMPILE="$CROSS" modules
rc=$?

if [ -f "$B/portinfo-board/portinfo_eth5.ko" ]; then
	echo "ko=$(stat -c %s "$B/portinfo-board/portinfo_eth5.ko")"
	sha256sum "$B/portinfo-board/portinfo_eth5.ko"
else
	echo "build failed (rc=$rc)"
fi
exit $rc
