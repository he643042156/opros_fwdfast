#!/bin/bash
# Build the final EN7581 module set from this repository.
#
# This is the repo-facing counterpart of the lab's build_all.sh.  The lab
# script names the historical working trees (switch/, en7581_fp/); this
# repository ships the final trees (switch_work_c6/, en7581_fp_work_lag/),
# so the names and KBUILD_EXTRA_SYMBOLS paths are mapped here.
#
# Usage:
#   KDIR=<patched 6.18.60 kernel tree> \
#   TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl \
#   ./build_final.sh
#
# Optional: WORK=<modules dir>  CROSS_COMPILE=<prefix>
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60-realdev}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
W=${WORK:-$HERE}
CROSS=${CROSS_COMPILE:-aarch64-openwrt-linux-musl-}

export PATH=$T/bin:$PATH
export STAGING_DIR=$T

SYMVERS_BASE=8d6da9db5ce4ff59b5532d0db282842a2d023a1846e6c8a7a08d148c90476b7f
if [ -f "$K/Module.symvers" ]; then
	got=$(sha256sum "$K/Module.symvers" | awk '{print $1}')
	[ "$got" = "$SYMVERS_BASE" ] || \
		echo "WARNING: $K/Module.symvers is $got (baseline $SYMVERS_BASE)" >&2
fi

# Build order satisfies symbol dependencies:
#   packet_hook -> phy_helper -> switch_work_c6 -> cls_linear -> cls_fw -> imq
#   -> en7581_fp_work_lag -> rest
MODS="packet_hook mpls_fp cls_linear cls_fw pppoefp xt_misc l2tp vxlan2 unicl phy_helper switch_work_c6 traffic_gen dot1x romon alder_eth en7581_fp_work_lag imq"

rc_all=0
for m in $MODS; do
	[ -f "$W/$m/Makefile" ] || { echo "$m: no Makefile, skipped"; continue; }

	case "$m" in
	packet_hook|cls_linear|cls_fw)
		extra=() ;;
	imq)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/cls_fw/Module.symvers $W/cls_linear/Module.symvers") ;;
	switch_work_c6)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/phy_helper/Module.symvers $W/packet_hook/Module.symvers") ;;
	alder_eth|en7581_fp_work_lag)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/switch_work_c6/Module.symvers $W/phy_helper/Module.symvers $W/packet_hook/Module.symvers") ;;
	*)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/packet_hook/Module.symvers") ;;
	esac

	make -C "$K" M="$W/$m" "${extra[@]}" ARCH=arm64 \
		CROSS_COMPILE="$CROSS" modules \
		> "/tmp/build_$m.log" 2>&1
	rc=$?

	case "$m" in
	switch_work_c6)    ko="$W/$m/switch.ko" ;;
	en7581_fp_work_lag) ko="$W/$m/en7581_fp.ko" ;;
	*)                 ko="$W/$m/$m.ko" ;;
	esac

	printf "%-22s rc=%s" "$m" "$rc"
	if [ -f "$ko" ]; then
		printf "  ko=%s sha=%s" "$(stat -c %s "$ko")" "$(sha256sum "$ko" | cut -c1-16)"
	fi
	echo
	if [ $rc -ne 0 ]; then
		rc_all=1
		grep -E "error:" "/tmp/build_$m.log" | head -5
	fi
done

echo
if [ -f "$K/Module.symvers" ]; then
	echo "kernel Module.symvers: $(sha256sum "$K/Module.symvers" | awk '{print $1}')"
	echo "baseline              : $SYMVERS_BASE"
fi
exit $rc_all
