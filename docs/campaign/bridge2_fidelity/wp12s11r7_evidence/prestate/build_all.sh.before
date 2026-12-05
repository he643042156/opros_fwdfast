#!/bin/bash
# Build every reconstructed module against the patched kernel copy.
set -u
K=${KDIR:-/home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60}
T=${TOOLCHAIN:-/home/free/xg-040g-md/src/ponwrt/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl}
W=${WORK:-/home/free/xg-040g-md/fwdfast_rea/work/fwdfast_kmod}
export PATH=$T/bin:$PATH
export STAGING_DIR=$T
rc_all=0
# Board load order: packet_hook -> phy_helper -> switch -> air_en8811h -> en7581_fp.
# Build order also satisfies symbol dependencies: phy_helper before switch
# (INTEGRATION_TODO 15/60-61) and cls_linear -> cls_fw -> imq, because imq
# imports fw_lockless_classify and linear_lockless_classify.
for m in packet_hook mpls_fp cls_linear cls_fw pppoefp xt_misc l2tp vxlan2 unicl phy_helper switch traffic_gen dot1x romon alder_eth en7581_fp imq; do
	[ -f "$W/$m/Makefile" ] || { echo "$m: no Makefile, skipped"; continue; }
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
		> "/tmp/build_$m.log" 2>&1
	rc=$?
	printf "%-12s rc=%s" "$m" "$rc"
	if [ -f "$W/$m/$m.ko" ]; then
		printf "  ko=%s" "$(stat -c %s "$W/$m/$m.ko")"
	fi
	echo
	[ $rc -ne 0 ] && { rc_all=1; grep -E "error:" "/tmp/build_$m.log" | head -5; }
done
exit $rc_all
