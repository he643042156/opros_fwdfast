// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_probe.c - QEMU/board kernel-path probe for the recovered mesh.ko.
 *
 * Exercises the official 0x89f5/0x89f7 UAPI directly (no RouterOS daemon):
 *   1. create a mesh instance ("s11k") through the dummy "mesh" device
 *   2. attach a free Ethernet port (default ether2) and set the encapsulation
 *      port profile used by the daemon for wireless-type ports (0x23a02)
 *   3. add a source FDB entry with FORWARD + ENCAP_US bits (0x20400)
 *   4. REXMIT a broadcast probe frame (inner EtherType 0x88b5)
 * The frame must appear on the port's wire as:
 *   dst[6] src[6] 9a aa seq[4] 88 b5 "MESH-9AAA-PROBE"
 * (the host-order 0xAA9A shim is stored little-endian, so the wire
 * EtherType is 0x9AAA).
 *
 * Modes:
 *   mesh_probe encap [port] [src-mac] [payload]
 *   mesh_probe cleanup [port]
 *
 * Build (static):
 *   aarch64-openwrt-linux-musl-gcc -O2 -static -o mesh_probe mesh_probe.c
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <net/if.h>
#include <unistd.h>

#define MESH_IOCTL_IFACE_ADD	0x89f5
#define MESH_IOCTL_IFACE_DEL	0x89f6
#define MESH_IOCTL_INSTANCE	0x89f7

#define MESH_CMD_PORT_DEL	3
#define MESH_CMD_PORT_ADD	2
#define MESH_CMD_PORT_SETCFG	4
#define MESH_CMD_FDB_ADD	5
#define MESH_CMD_REXMIT		11

#define MESH_PCFG_WIRELESS	0x23a02u
#define MESH_FDB_FORWARD	0x00000400u
#define MESH_FDB_ENCAP_US	0x00020000u

struct mesh_iface_arg {
	char name[16];
	uint32_t value;
} __attribute__((packed));

struct mesh_ioc {
	uint32_t cmd;
	int32_t ifindex;
	uint8_t data[512];
	uint32_t len;
	uint32_t out;
	uint32_t outlen;
} __attribute__((packed));

_Static_assert(sizeof(struct mesh_iface_arg) == 0x14, "iface arg size");
_Static_assert(sizeof(struct mesh_ioc) == 0x214, "mesh ioc size");

static int kfd = -1;
static int failures;

static void check(int cond, const char *what, int ret)
{
	printf("%s: %s ret=%d errno=%d\n", cond ? "PASS" : "FAIL", what, ret,
	       errno);
	if (!cond)
		failures++;
}

static int ifio(const char *name, unsigned long cmd, void *arg)
{
	struct ifreq ifr;

	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	ifr.ifr_data = arg;
	return ioctl(kfd, cmd, &ifr);
}

static int mio(const char *mesh, struct mesh_ioc *ioc)
{
	return ifio(mesh, MESH_IOCTL_INSTANCE, ioc);
}

static int parse_mac(const char *s, uint8_t mac[6])
{
	unsigned int v[6];
	if (sscanf(s, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4],
		   &v[5]) != 6)
		return -1;
	for (int i = 0; i < 6; i++)
		mac[i] = (uint8_t)v[i];
	return 0;
}

static int cmd_port(const char *mesh, int idx, uint32_t cmd, uint32_t cfg,
		    uint32_t len)
{
	struct mesh_ioc ioc;

	memset(&ioc, 0, sizeof(ioc));
	ioc.cmd = cmd;
	ioc.ifindex = idx;
	if (len) {
		memcpy(ioc.data, &cfg, 4);
		ioc.len = len;
	}
	return mio(mesh, &ioc);
}

static int cmd_fdb_add(const char *mesh, int idx, const uint8_t mac[6])
{
	struct mesh_ioc ioc;
	uint32_t flags = MESH_FDB_FORWARD | MESH_FDB_ENCAP_US;
	uint32_t age = 100000;	/* clock_t; long enough for the capture */
	uint32_t override = 0;

	memset(&ioc, 0, sizeof(ioc));
	ioc.cmd = MESH_CMD_FDB_ADD;
	ioc.ifindex = idx;
	memcpy(ioc.data, mac, 6);
	memcpy(ioc.data + 8, &flags, 4);
	memcpy(ioc.data + 12, &age, 4);
	memcpy(ioc.data + 16, &override, 4);
	ioc.len = 0x14;
	return mio(mesh, &ioc);
}

static int cmd_rexmit(const char *mesh, const uint8_t src[6],
		      const char *payload)
{
	struct mesh_ioc ioc;
	uint8_t *f;
	uint32_t flen, plen = (uint32_t)strlen(payload);

	memset(&ioc, 0, sizeof(ioc));
	f = ioc.data + 4;
	memset(f, 0xff, 6);		/* broadcast destination */
	memcpy(f + 6, src, 6);
	f[12] = 0x88;
	f[13] = 0xb5;			/* inner EtherType */
	memcpy(f + 14, payload, plen);
	flen = 14 + plen;
	memcpy(ioc.data, &flen, 4);
	ioc.cmd = MESH_CMD_REXMIT;
	ioc.ifindex = 0;
	ioc.len = 4 + flen;
	ioc.outlen = 0;
	return mio(mesh, &ioc);
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "encap";
	const char *port = argc > 2 ? argv[2] : "ether2";
	const char *srcs = argc > 3 ? argv[3] : "02:11:22:33:44:55";
	const char *payload = argc > 4 ? argv[4] : "MESH-9AAA-PROBE";
	uint8_t src[6];
	struct mesh_iface_arg arg;
	int pidx, ret;

	setbuf(stdout, NULL);
	if (parse_mac(srcs, src)) {
		fprintf(stderr, "bad source mac %s\n", srcs);
		return 2;
	}
	pidx = if_nametoindex(port);
	if (!pidx) {
		fprintf(stderr, "no such interface %s\n", port);
		return 2;
	}
	kfd = socket(AF_INET, SOCK_DGRAM, 0);
	if (kfd < 0) {
		perror("socket");
		return 2;
	}

	if (!strcmp(mode, "cleanup")) {
		ret = cmd_port("s11k", pidx, MESH_CMD_PORT_DEL, 0, 0);
		check(ret == 0, "PORT_DEL", ret);
		memset(&arg, 0, sizeof(arg));
		strncpy(arg.name, "s11k", sizeof(arg.name) - 1);
		ret = ifio("mesh", MESH_IOCTL_IFACE_DEL, &arg);
		check(ret == 0, "IFACE_DEL", ret);
		printf("%s: %d failure(s)\n",
		       failures ? "RESULT FAIL" : "RESULT PASS", failures);
		return failures ? 1 : 0;
	}

	memset(&arg, 0, sizeof(arg));
	strncpy(arg.name, "s11k", sizeof(arg.name) - 1);
	ret = ifio("mesh", MESH_IOCTL_IFACE_ADD, &arg);
	check(ret == 0, "IFACE_ADD s11k", ret);
	if (ret)
		return 1;
	printf("INFO: s11k ifindex=%u port=%s pidx=%d\n", arg.value, port,
	       pidx);

	ret = cmd_port("s11k", pidx, MESH_CMD_PORT_ADD, MESH_PCFG_WIRELESS, 4);
	check(ret == 0, "PORT_ADD (cfg 0x23a02)", ret);
	if (ret)
		return 1;
	ret = cmd_port("s11k", pidx, MESH_CMD_PORT_SETCFG, MESH_PCFG_WIRELESS,
		       4);
	check(ret == 0, "PORT_SETCFG 0x23a02", ret);
	ret = cmd_fdb_add("s11k", pidx, src);
	check(ret == 0, "FDB_ADD src flags 0x20400", ret);
	ret = cmd_rexmit("s11k", src, payload);
	check(ret == 0, "REXMIT broadcast", ret);

	printf("INFO: expect wire dst=ff:ff:ff:ff:ff:ff src=%s ethertype=9aaa "
	       "inner=88b5 payload=%s\n", srcs, payload);
	printf("%s: %d failure(s)\n",
	       failures ? "RESULT FAIL" : "RESULT PASS", failures);
	return failures ? 1 : 0;
}
