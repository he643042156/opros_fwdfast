# SPDX-License-Identifier: GPL-2.0
#
# sstp.ko - RouterOS SSTP data plane, recovered from the official 7.26beta7
# bndl/ppp/lib/modules/5.6.3/misc/sstp.ko
# (sha256 a43e9e2c9d47ce3826f567a6c0333e73d67b3b246075b79bccb53f9be34030a1).
#
# Build against the k149 6.18.60 tree (out-of-tree kbuild):
#   make -C <linux-6.18.60-149-src> O=<build149> M=$PWD \
#        ARCH=arm64 CROSS_COMPILE=aarch64-openwrt-linux-musl- modules
#
# The official /nova/bin/ppp loads it as "misc/sstp.ko".  It needs
# hmac(sha1) at ADD time (CONFIG_CRYPTO_SHA1=m -> crypto/sha1.ko), and
# cbc(aes)/gcm(aes) from the builtin crypto templates.

obj-m := sstp.o

sstp-y := sstp_main.o sstp_socket.o sstp_tls.o
