#!/bin/bash
# Verify all reconstructed modules: build, metadata, exports, hashes.
set -u
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
W=${WORK:-/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod}
export PATH=$T/bin:$PATH
export STAGING_DIR=$T
# Board load order: packet_hook -> phy_helper -> switch -> air_en8811h -> en7581_fp.
# Build order: phy_helper before switch; cls_linear -> cls_fw -> imq.
MODS="packet_hook mpls_fp cls_linear cls_fw pppoefp xt_misc l2tp vxlan2 unicl phy_helper switch traffic_gen dot1x romon alder_eth en7581_fp imq"
OUT=${1:-/tmp/fwdfast_kmod_verify.txt}

exec > >(tee "$OUT") 2>&1
echo "kernel: $K"
echo "work:   $W"
echo

fail=0
for m in $MODS; do
	echo "=== $m ==="
	if [ ! -f "$W/$m/Makefile" ]; then
		echo "  no Makefile (not started)"
		continue
	fi
	# packet_hook exports the fast-path ABI; cls_linear/cls_fw consume none of it.
	# switch imports phy_helper phy_* symbols; alder_eth/en7581_fp also import
	# switch_* and phy_helper; imq imports both classifier exports.
	case "$m" in
	packet_hook|cls_linear|cls_fw)
		extra=() ;;
	imq)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/cls_fw/Module.symvers $W/cls_linear/Module.symvers") ;;
	switch)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/phy_helper/Module.symvers $W/packet_hook/Module.symvers") ;;
	alder_eth|en7581_fp)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/switch/Module.symvers $W/phy_helper/Module.symvers $W/packet_hook/Module.symvers") ;;
	*)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/packet_hook/Module.symvers") ;;
	esac
	make -C "$K" M=$W/$m "${extra[@]}" ARCH=arm64 \
		CROSS_COMPILE=aarch64-openwrt-linux-musl- modules \
		> "/tmp/verify_$m.log" 2>&1
	rc=$?
	echo "  build rc=$rc"
	[ $rc -ne 0 ] && { fail=1; grep -E "error:" "/tmp/verify_$m.log" | head -5; }
	ko=$W/$m/$m.ko
	if [ -f "$ko" ]; then
		echo "  ko size: $(stat -c %s "$ko")"
		modinfo "$ko" 2>/dev/null | grep -E "^(name|vermagic|depends):" | sed "s/^/  /"
		echo "  sha256: $(sha256sum "$ko" | cut -c1-64)"
		echo "  undefined symbols (first 15):"
		aarch64-linux-gnu-nm -u "$ko" 2>/dev/null | awk "{print \$2}" | sort -u | \
			head -15 | sed "s/^/    /"
		if aarch64-linux-gnu-nm -u "$ko" 2>/dev/null | grep -qiE "fwdfast|fastpath_register_hw"; then
			echo "  ERROR: references fwdfast symbols"
			fail=1
		fi
	else
		echo "  no .ko"
		fail=1
	fi
	echo
done
echo "overall: $([ $fail -eq 0 ] && echo PASS || echo FAIL)"
exit $fail
