#!/bin/bash
# Build every generic RouterOS module in opros_fwdfast.
#
# Usage:
#   KDIR=<patched 6.18.60 kernel tree> \
#   TOOLCHAIN=<PONWRT>/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.4.0_musl \
#   ./build_all.sh
#
#   CHECK_ONLY=1 ./build_all.sh   # resolve paths / print commands, no build
#
# The platform backend (en7581_fp) and alder_eth are NOT here; see
# opros_dev/modules/build_backend.sh.
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
K=${KDIR:?KDIR is required (patched 6.18.60 kernel tree)}
T=${TOOLCHAIN:?TOOLCHAIN is required (PONWRT staging toolchain)}
W=${WORK:-$HERE}
CROSS=${CROSS_COMPILE:-aarch64-openwrt-linux-musl-}
SYMVERS_BASE=b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b

export PATH=$T/bin:$PATH
export STAGING_DIR=$T

# Build order satisfies symbol dependencies and mirrors the official load order:
#   packet_hook -> phy_helper -> switch_work_c6 -> bridge2
#   -> cls_linear -> cls_fw -> imq -> classifiers/others -> mesh -> ovpn
MODS="packet_hook phy_helper switch_work_c6 bridge2 cls_linear cls_fw imq mpls_fp pppoefp xt_misc l2tp vxlan2 unicl traffic_gen dot1x romon mesh ovpn"

if [ ! -f "$K/Makefile" ]; then
	echo "ERROR: KDIR does not look like a kernel tree: $K" >&2
	exit 2
fi
if [ ! -d "$T/bin" ]; then
	echo "ERROR: TOOLCHAIN has no bin/: $T" >&2
	exit 2
fi

# Module.symvers discipline: backup before any external modpost, restore on exit.
SYMVERS_BAK=""
restore_symvers() {
	[ -n "$SYMVERS_BAK" ] && [ -f "$SYMVERS_BAK" ] || return 0
	cp -f "$SYMVERS_BAK" "$K/Module.symvers"
	got=$(sha256sum "$K/Module.symvers" | awk '{print $1}')
	[ "$got" = "$SYMVERS_BASE" ] || \
		echo "WARNING: restored Module.symvers sha256=$got (baseline $SYMVERS_BASE)" >&2
	rm -f "$SYMVERS_BAK"
}

rc_all=0
for m in $MODS; do
	if [ ! -f "$W/$m/Makefile" ] && [ ! -f "$W/$m/Kbuild" ]; then
		echo "$m: no Makefile/Kbuild" >&2
		rc_all=1
		continue
	fi
	case "$m" in
	packet_hook|cls_linear|cls_fw|ovpn)
		extra=() ;;
	imq)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/cls_fw/Module.symvers $W/cls_linear/Module.symvers") ;;
	switch_work_c6)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/phy_helper/Module.symvers $W/packet_hook/Module.symvers") ;;
	bridge2)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/packet_hook/Module.symvers $W/switch_work_c6/Module.symvers") ;;
	*)
		extra=("KBUILD_EXTRA_SYMBOLS=$W/packet_hook/Module.symvers") ;;
	esac
	case "$m" in
	switch_work_c6) ko="$W/$m/switch.ko" ;;
	*)              ko="$W/$m/$m.ko" ;;
	esac

	if [ "${CHECK_ONLY:-0}" = "1" ]; then
		printf "CHECK %-16s dir=%s kbuild=%s ko=%s extra=%s\n" \
			"$m" "$W/$m" "$([ -f "$W/$m/Kbuild" ] && echo Kbuild || echo Makefile)" \
			"$ko" "${extra[*]:-none}"
		[ -f "$ko" ] && echo "      existing product: $(stat -c %s "$ko") B"
		continue
	fi

	if [ -z "$SYMVERS_BAK" ] && [ -f "$K/Module.symvers" ]; then
		SYMVERS_BAK=$(mktemp /tmp/Module.symvers.bak.XXXXXX)
		cp -f "$K/Module.symvers" "$SYMVERS_BAK"
		trap restore_symvers EXIT INT TERM
	fi

	make -C "$K" M="$W/$m" "${extra[@]}" ARCH=arm64 \
		CROSS_COMPILE="$CROSS" modules \
		> "/tmp/build_$m.log" 2>&1
	rc=$?
	printf "%-16s rc=%s" "$m" "$rc"
	if [ -f "$ko" ]; then
		printf "  ko=%s sha=%s" "$(stat -c %s "$ko")" "$(sha256sum "$ko" | cut -c1-16)"
	fi
	echo
	if [ $rc -ne 0 ]; then
		rc_all=1
		grep -E "error:" "/tmp/build_$m.log" | head -5
	fi
done

if [ "${CHECK_ONLY:-0}" = "1" ]; then
	echo "CHECK_ONLY=1: all paths resolved (no build invoked)"
	exit $rc_all
fi

restore_symvers
trap - EXIT INT TERM
echo
if [ -f "$K/Module.symvers" ]; then
	echo "kernel Module.symvers: $(sha256sum "$K/Module.symvers" | awk '{print $1}')"
	echo "baseline             : $SYMVERS_BASE"
fi
exit $rc_all
