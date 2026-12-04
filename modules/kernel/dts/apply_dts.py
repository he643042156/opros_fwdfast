#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Idempotently install en7581-xg-040g-md-fp.dts into a Linux 6.18 kernel tree.

STAGED ONLY - the DTS-drafting agent never ran this against the ros-kernel
tree.  The kernel-config stage runs it on the writable copy:

    python3 apply_dts.py --tree /home/free/xg-040g-md/fwdfast_rea/ros-kernel/linux-6.18.60 [--dry-run]

Actions, each skipped when already done:
  1. copy en7581-xg-040g-md-fp.dts to arch/arm64/boot/dts/airoha/
  2. add "dtb-$(CONFIG_ARCH_AIROHA) += en7581-xg-040g-md-fp.dtb" to the
     airoha DTS Makefile

The staged DTS is self-contained (it folds the PONWRT an7581 board stack),
so no extra target/linux/airoha/dts files have to be copied in.

Safety:
  * refuses to overwrite an existing DTS with different contents unless
    --force is given (so a hand-edited board file is never clobbered)
  * never edits any other file, never runs make, never touches git
"""

import argparse
import hashlib
import shutil
import sys
from pathlib import Path

DTB_LINE = "dtb-$(CONFIG_ARCH_AIROHA) += en7581-xg-040g-md-fp.dtb"
DTS_NAME = "en7581-xg-040g-md-fp.dts"
REL_DIR = Path("arch/arm64/boot/dts/airoha")
MAKEFILE = REL_DIR / "Makefile"


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def normalized(line: str) -> str:
    """Whitespace-insensitive Makefile line key (tabs vs spaces)."""
    return " ".join(line.split())


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tree", required=True, type=Path,
                    help="kernel tree root (contains arch/arm64/boot/dts/airoha)")
    ap.add_argument("--dts", type=Path,
                    default=Path(__file__).with_name(DTS_NAME),
                    help="source DTS (default: next to this script)")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--force", action="store_true",
                    help="overwrite a target DTS with different contents")
    args = ap.parse_args()

    tree = args.tree.resolve()
    src = args.dts.resolve()
    if not src.is_file():
        print(f"error: source DTS not found: {src}", file=sys.stderr)
        return 2
    airoha = tree / REL_DIR
    if not airoha.is_dir():
        print(f"error: not a kernel tree (missing {airoha})", file=sys.stderr)
        return 2

    dst = airoha / DTS_NAME
    if dst.exists():
        if sha(dst) == sha(src):
            print(f"dts: up to date: {dst}")
        elif not args.force:
            print(f"error: {dst} exists with different contents; "
                  f"re-run with --force to replace it", file=sys.stderr)
            return 1
        else:
            print(f"dts: replace: {dst}")
            if not args.dry_run:
                shutil.copyfile(src, dst)
    else:
        print(f"dts: install: {src} -> {dst}")
        if not args.dry_run:
            shutil.copyfile(src, dst)

    mk = tree / MAKEFILE
    if not mk.is_file():
        print(f"error: missing {mk}", file=sys.stderr)
        return 2
    lines = mk.read_text().splitlines()
    if any(normalized(l) == normalized(DTB_LINE) for l in lines):
        print(f"makefile: already present in {mk}")
    else:
        # Insert after the last existing airoha dtb line, else at the end.
        idx = max((i for i, l in enumerate(lines)
                   if "dtb-$(CONFIG_ARCH_AIROHA)" in l),
                  default=len(lines) - 1)
        lines.insert(idx + 1, DTB_LINE)
        print(f"makefile: add after line {idx + 1} of {mk}")
        if not args.dry_run:
            mk.write_text("\n".join(lines) + "\n")

    if args.dry_run:
        print("dry-run: no files changed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
