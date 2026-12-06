#!/bin/bash
# Verify all generic modules: build, metadata, exports, hashes.
#
# Usage:
#   KDIR=<patched kernel tree> TOOLCHAIN=<toolchain> ./verify.sh [out.txt]
set -u

HERE=$(cd "$(dirname "$0")" && pwd)
K=${KDIR:?KDIR is required (patched 6.18.60 kernel tree)}
T=${TOOLCHAIN:?TOOLCHAIN is required (PONWRT staging toolchain)}
W=${WORK:-$HERE}
CROSS=${CROSS_COMPILE:-aarch64-openwrt-linux-musl-}
SYMVERS_BASE=b2d2f7c81da1dc42e8ec57c07081a56504f136dcf1211a874a24f853e3b2754b

export PATH=$T/bin:$PATH
export STAGING_DIR=$T

MODS="packet_hook phy_helper switch_work_c6 bridge2 cls_linear cls_fw imq mpls_fp pppoefp xt_misc l2tp vxlan2 unicl traffic_gen dot1x romon mesh ovpn"
OUT=${1:-/tmp/opros_fwdfast_verify.txt}

SYMVERS_BAK=""
restore_symvers() {
	[ -n "$SYMVERS_BAK" ] && [ -f "$SYMVERS_BAK" ] || return 0
	cp -f "$SYMVERS_BAK" "$K/Module.symvers"; rm -f "$SYMVERS_BAK"
}

exec > >(tee "$OUT") 2>&1
echo "kernel: $K"
echo "work:   $W"
echo

fail=0
for m in $MODS; do
	echo "=== $m ==="
	if [ ! -f "$W/$m/Makefile" ] && [ ! -f "$W/$m/Kbuild" ]; then
		echo "  no Makefile/Kbuild (not started)"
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

	if [ -z "$SYMVERS_BAK" ] && [ -f "$K/Module.symvers" ]; then
		SYMVERS_BAK=$(mktemp /tmp/Module.symvers.bak.XXXXXX)
		cp -f "$K/Module.symvers" "$SYMVERS_BAK"
		trap restore_symvers EXIT INT TERM
	fi

	make -C "$K" M="$W/$m" "${extra[@]}" ARCH=arm64 \
		CROSS_COMPILE="$CROSS" modules \
		> "/tmp/verify_$m.log" 2>&1
	rc=$?
	echo "  build rc=$rc"
	[ $rc -ne 0 ] && { fail=1; grep -E "error:" "/tmp/verify_$m.log" | head -5; }
	if [ -f "$ko" ]; then
		echo "  ko size: $(stat -c %s "$ko")"
		modinfo "$ko" 2>/dev/null | grep -E "^(name|vermagic|depends):" | sed "s/^/  /"
		echo "  sha256: $(sha256sum "$ko" | cut -c1-64)"
		NM="${CROSS}nm"
		command -v "$NM" >/dev/null 2>&1 || NM=aarch64-linux-gnu-nm
		echo "  undefined symbols (first 15):"
		"$NM" -u "$ko" 2>/dev/null | awk '{print $2}' | sort -u | \
			head -15 | sed "s/^/    /"
		if "$NM" -u "$ko" 2>/dev/null | grep -qiE "fwdfast|fastpath_register_hw"; then
			echo "  ERROR: references removed fwdfast symbols"
			fail=1
		fi
	else
		echo "  no .ko"
		fail=1
	fi
	echo
done

restore_symvers
trap - EXIT INT TERM
if [ -f "$K/Module.symvers" ]; then
	got=$(sha256sum "$K/Module.symvers" | awk '{print $1}')
	echo "Module.symvers: $got"
	[ "$got" = "$SYMVERS_BASE" ] || echo "WARNING: baseline is $SYMVERS_BASE"
fi
echo "overall: $([ $fail -eq 0 ] && echo PASS || echo FAIL)"
exit $fail
