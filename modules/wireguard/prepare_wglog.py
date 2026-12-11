#!/usr/bin/env python3
# Generate the RouterOS wglog-integrated wireguard source and the kernel patch
# from the pristine 6.18.60 tree (kernel #152 source).
import os, shutil, subprocess, sys

KSRC = "/home/free/xg-040g-md/fwdfast_rea/work/kernel149/linux-6.18.60-151-src"
C = "/home/free/xg-040g-md/fwdfast_rea/work/pon_campaign/netfix_vendor_20261211"
SRC = C + "/src/wglog"
NEW = SRC + "/wireguard"
OLD = SRC + "/pristine"
PO = SRC + "/patch_old"
PN = SRC + "/patch_new"

def die(msg):
    print("FAIL:", msg)
    sys.exit(1)

def read(p):
    with open(p, encoding="utf-8", errors="surrogateescape") as f:
        return f.read()

def write(p, s):
    with open(p, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(s)

def insert_after(s, anchor, add, name):
    if anchor not in s:
        die("anchor not found in %s: %r" % (name, anchor[:60]))
    return s.replace(anchor, anchor + add, 1)

def insert_before(s, anchor, add, name):
    if anchor not in s:
        die("anchor not found in %s: %r" % (name, anchor[:60]))
    i = s.index(anchor)
    return s[:i] + add + s[i:]

# ---- clean and copy pristine ----
for d in (NEW, OLD, PO, PN):
    shutil.rmtree(d, ignore_errors=True)
os.makedirs(NEW)
os.makedirs(OLD)
os.makedirs(PO + "/drivers/net/wireguard")
os.makedirs(PO + "/include/uapi/linux")
os.makedirs(PN + "/drivers/net/wireguard")
os.makedirs(PN + "/include/uapi/linux")

wgsrc = KSRC + "/drivers/net/wireguard"
for fn in os.listdir(wgsrc):
    if not os.path.isfile(os.path.join(wgsrc, fn)):
        if os.path.isdir(os.path.join(wgsrc, fn)):
            shutil.copytree(os.path.join(wgsrc, fn),
                            os.path.join(NEW, fn), dirs_exist_ok=True)
        continue
    shutil.copy2(os.path.join(wgsrc, fn), os.path.join(NEW, fn))
    shutil.copy2(os.path.join(wgsrc, fn), os.path.join(OLD, fn))

# ---- new files ----
for fn in ("logger.c", "logger.h", "wglog_uapi.h"):
    shutil.copy2(os.path.join(SRC, fn), os.path.join(NEW, fn))

# ---- device.c ----
p = NEW + "/device.c"
s = read(p)
s = insert_after(s, '#include "device.h"\n', '#include "logger.h"\n', "device.c")
s = insert_after(s, '\tpr_debug("%s: Interface destroyed\\n", dev->name);\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, dev, NULL, "Interface deleted");\n',
                 "device.c del")
s = insert_after(s, '\tpr_debug("%s: Interface created\\n", dev->name);\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, dev, NULL, "Interface created");\n',
                 "device.c new")
write(p, s)

# ---- peer.c ----
p = NEW + "/peer.c"
s = read(p)
s = insert_after(s, '#include "peer.h"\n', '#include "logger.h"\n', "peer.c")
s = insert_after(s,
                 '\tpr_debug("%s: Peer %llu created\\n", wg->dev->name, peer->internal_id);\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, wg->dev, peer, "Peer created");\n',
                 "peer.c created")
s = insert_after(s,
                 '\tpr_debug("%s: Peer %llu (%pISpfsc) destroyed\\n",\n'
                 '\t\t peer->device->dev->name, peer->internal_id,\n'
                 '\t\t &peer->endpoint.addr);\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, peer->device->dev, peer, "Peer destroyed");\n',
                 "peer.c destroyed")
write(p, s)

# ---- socket.c ----
p = NEW + "/socket.c"
s = read(p)
s = insert_after(s, '#include "socket.h"\n', '#include "logger.h"\n', "socket.c")
s = insert_after(s,
                 '\t\tpr_err("%s: Could not create IPv4 socket\\n", wg->dev->name);\n',
                 '\t\twg_log(WGLOG_LEVEL_ERROR, wg->dev, NULL, "Could not create IPv4 socket");\n',
                 "socket.c v4")
s = insert_after(s,
                 '\t\t\tpr_err("%s: Could not create IPv6 socket\\n",\n'
                 '\t\t\t       wg->dev->name);\n',
                 '\t\t\twg_log(WGLOG_LEVEL_ERROR, wg->dev, NULL, "Could not create IPv6 socket");\n',
                 "socket.c v6")
write(p, s)

# ---- timers.c ----
p = NEW + "/timers.c"
s = read(p)
s = insert_after(s, '#include "timers.h"\n', '#include "logger.h"\n', "timers.c")
s = insert_after(s,
                 '\t\tpr_debug("%s: Handshake for peer %llu (%pISpfsc) did not complete after %d attempts, giving up\\n",\n'
                 '\t\t\t peer->device->dev->name, peer->internal_id,\n'
                 '\t\t\t &peer->endpoint.addr, (int)MAX_TIMER_HANDSHAKES + 2);\n',
                 '\t\twg_log(WGLOG_LEVEL_DEBUG, peer->device->dev, peer,\n'
                 '\t\t\t "Handshake for peer did not complete after %d attempts, giving up",\n'
                 '\t\t\t MAX_TIMER_HANDSHAKES + 2);\n',
                 "timers.c giveup")
s = insert_after(s,
                 '\t\tpr_debug("%s: Handshake for peer %llu (%pISpfsc) did not complete after %d seconds, retrying (try %d)\\n",\n'
                 '\t\t\t peer->device->dev->name, peer->internal_id,\n'
                 '\t\t\t &peer->endpoint.addr, (int)REKEY_TIMEOUT,\n'
                 '\t\t\t peer->timer_handshake_attempts + 1);\n',
                 '\t\twg_log(WGLOG_LEVEL_DEBUG, peer->device->dev, peer,\n'
                 '\t\t\t "Handshake for peer did not complete after %d seconds, retrying (try %d)",\n'
                 '\t\t\t REKEY_TIMEOUT, peer->timer_handshake_attempts + 1);\n',
                 "timers.c retry")
s = insert_after(s,
                 '\tpr_debug("%s: Retrying handshake with peer %llu (%pISpfsc) because we stopped hearing back after %d seconds\\n",\n'
                 '\t\t peer->device->dev->name, peer->internal_id,\n'
                 '\t\t &peer->endpoint.addr, (int)(KEEPALIVE_TIMEOUT + REKEY_TIMEOUT));\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, peer->device->dev, peer,\n'
                 '\t\t "Retrying handshake with peer because we stopped hearing back after %d seconds",\n'
                 '\t\t KEEPALIVE_TIMEOUT + REKEY_TIMEOUT);\n',
                 "timers.c retrying")
s = insert_after(s,
                 '\tpr_debug("%s: Zeroing out all keys for peer %llu (%pISpfsc), since we haven\'t received a new one in %d seconds\\n",\n'
                 '\t\t peer->device->dev->name, peer->internal_id,\n'
                 '\t\t &peer->endpoint.addr, (int)REJECT_AFTER_TIME * 3);\n',
                 '\twg_log(WGLOG_LEVEL_DEBUG, peer->device->dev, peer,\n'
                 '\t\t "Zeroing out all keys for peer, since we haven\'t received a new one in %d seconds",\n'
                 '\t\t REJECT_AFTER_TIME * 3);\n',
                 "timers.c zero")
write(p, s)

# ---- main.c ----
p = NEW + "/main.c"
s = read(p)
s = insert_after(s, '#include "version.h"\n', '#include "logger.h"\n', "main.c")
s = insert_before(s, '\twg_noise_init();\n', '\twg_logger_init();\n', "main.c init")
s = insert_after(s,
                 'static void __exit wg_mod_exit(void)\n{\n'
                 '\twg_genetlink_uninit();\n\twg_device_uninit();\n',
                 '\twg_logger_uninit();\n', "main.c exit")
write(p, s)

# ---- Makefile ----
p = NEW + "/Makefile"
s = read(p)
s = insert_after(s, 'wireguard-y += netlink.o\n', 'wireguard-y += logger.o\n', "Makefile")
write(p, s)

# ---- uapi header: patch copy (for the delivered patch) ----
uapi = KSRC + "/include/uapi/linux/wireguard.h"
u = read(uapi)
block = '''
#define WGLOG_GENL_NAME "wglog"
#define WGLOG_GENL_VERSION 1

enum wglog_attribute {
	WGLOG_A_UNSPEC,
	WGLOG_A_MESSAGE,
	WGLOG_A_DEV_IFNAME,
	WGLOG_A_DEV_IFINDEX,
	WGLOG_A_PEER_PUBLIC_KEY,
	WGLOG_A_LEVEL,
	__WGLOG_A_MAX
};
#define WGLOG_A_MAX (__WGLOG_A_MAX - 1)

enum wglog_level {
	WGLOG_LEVEL_DEBUG,
	WGLOG_LEVEL_ERROR
};

'''
u2 = insert_before(u, '#endif /* _WG_UAPI_WIREGUARD_H */\n', block, "uapi")
write(PO + "/include/uapi/linux/wireguard.h", u)
write(PN + "/include/uapi/linux/wireguard.h", u2)

# ---- patch trees: copy pristine + modified changed files ----
changed = ["Makefile", "main.c", "device.c", "peer.c", "socket.c", "timers.c"]
for fn in changed:
    shutil.copy2(os.path.join(OLD, fn), os.path.join(PO, "drivers/net/wireguard", fn))
    shutil.copy2(os.path.join(NEW, fn), os.path.join(PN, "drivers/net/wireguard", fn))
for fn in ("logger.c", "logger.h", "wglog_uapi.h"):
    shutil.copy2(os.path.join(NEW, fn), os.path.join(PN, "drivers/net/wireguard", fn))

patch = C + "/kernel/0015-ros-wglog-vendor-genl.patch"
os.makedirs(C + "/kernel", exist_ok=True)
with open(patch, "w", encoding="utf-8", errors="surrogateescape") as out:
    rc = subprocess.call(["diff", "-ruN", "patch_old", "patch_new"],
                         cwd=SRC, stdout=out)
if rc not in (0, 1):
    die("diff failed rc=%d" % rc)
print("PATCH", patch)
print("NEW SRC", NEW)
# apply self-check: patch -p1 into a fresh mini tree
chk = SRC + "/checktree"
shutil.rmtree(chk, ignore_errors=True)
shutil.copytree(PO, chk)
rc = subprocess.call(["patch", "-p1", "-s", "-d", chk, "-i", patch])
if rc != 0:
    die("patch apply self-check failed")
print("PATCH_APPLY_SELFCHECK_OK")
