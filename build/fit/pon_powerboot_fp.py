#!/usr/bin/env python3
"""Power-cycle XG-040G-MD, grab U-Boot, TFTP-boot the fwdfast-p0 FIT (WP6 copy)."""
import importlib.util
import os
import serial
import sys
import time

spec = importlib.util.spec_from_file_location("pon_boot", "/home/free/real/pon_boot.py")
pb = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pb)

RELAY = "/dev/ttyUSB0"

# WP6 fwdfast-p0 defaults. FP_BOOTARGS is byte-identical to
# /chosen/bootargs in /srv/tftp/xg-md/xg-md-fp-p0.dtb (599 B) and is set
# explicitly because U-Boot `setenv bootargs` overrides the FIT DTB.
FP_BOOTARGS = (
    "console=ttyS0,115200 ignore_loglevel rdinit=/init mtdram.total_size=8192 mtdparts=mtdram0:64k(boot),64k(p1),-(p2) ros.elf=/nova/bin/loader ros.keepinit=1 ros.bg=/nova/bin/sstore,/nova/bin/mode,/nova/bin/crossfig ros.boardname=xg-040g-md ros.nicup=1 ros.novirtiotest=1 ros.ueventinject=1 ros.netif=eth4 ros.cpuhide=1 ros.norename=1 ros.dbgsh=2222 ros.ip=192.168.50.136 ros.netmask=255.255.255.0 ros.gw=192.168.50.1 ros.insmoddelay=45 ros.insmod=/packet_hook.ko,/switch.ko,/phy_helper.ko,/air_en8811h.ko,/en7581_fp.ko,/xt_misc.ko,/cls_fw.ko,/ebtables.ko,/ebtable_filter.ko,/ebtable_nat.ko,/portinfo.ko"
)
ITB = os.environ.get("PON_ITB", "xg-md/xg-md-fwdfast-p0.itb")
DTB = os.environ.get("PON_DTB", "xg-md/xg-md-fp-p0.dtb")


def relay(frames):
    s = serial.Serial(RELAY, 9600, timeout=0.2)
    for f in frames:
        s.write(f)
        time.sleep(0.6)
    s.close()


print("POWER_CYCLE", flush=True)
relay([bytes([0xD0, 0x01])])      # all-on  -> power off
time.sleep(float(__import__("os").environ.get("PON_POWER_OFF", "15")))
relay([bytes([0xD0, 0x00])])      # all-off -> power on
time.sleep(1.0)

c = pb.Con()
ok = False
end = time.time() + 40
while time.time() < end:
    c.write(b"\r")
    out = c.pump(1.0, until=lambda b: b"AN758X>" in b)
    if b"AN758X>" in out:
        ok = True
        break
print("PROMPT", ok, flush=True)
if not ok:
    sys.exit(2)

ba = os.environ.get("PON_BOOTARGS", FP_BOOTARGS)
for cmd in ("setenv serverip 192.168.50.112",
            "setenv ipaddr 192.168.50.135",
            "setenv netmask 255.255.255.0",
            "setenv gatewayip 192.168.50.1",
            'setenv bootargs "%s"' % ba):
    c.cmd(cmd, 0.4)

out = c.cmd("tftpboot 0x88000000 %s" % ITB, 2.0)
buf = out
end = time.time() + 600
while time.time() < end:
    if b"Bytes transferred" in buf or b"TFTP error" in buf or b"\nAbort" in buf:
        break
    buf += c.pump(1.0)
print("TFTP_FIT", b"Bytes transferred" in buf, flush=True)
if b"Bytes transferred" not in buf:
    sys.exit(3)

out = c.cmd("tftpboot 0x8f000000 %s" % DTB, 1.0)
buf = out
end = time.time() + 30
while time.time() < end and b"Bytes transferred" not in buf:
    buf += c.pump(1.0)
print("TFTP_DTB", b"Bytes transferred" in buf, flush=True)

c.cmd("bootm 0x88000000", 0.2)
print("BOOTM_SENT", flush=True)
while True:
    c.pump(2.0)
    time.sleep(0.02)
