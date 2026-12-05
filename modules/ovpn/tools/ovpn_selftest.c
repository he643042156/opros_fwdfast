// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_selftest.c - minimal userspace driver for the recovered /dev/ovpn
 * UAPI.  Runs inside the QEMU guest as root and validates the control and
 * data plane without external crypto by using cipher "none" (0x80) and
 * auth "none" (0x04), i.e. authenc(digest_null,ecb(cipher_null)).
 *
 * Sequence (see wp12s11r9 dossier section 9):
 *   1. open /dev/ovpn, create two connected UDP sockets on loopback
 *   2. ioctl OVPN_IOC_ADD with the exact 0x144-byte structure
 *   3. verify name/gateway/ifindex copy-back and netdev existence
 *   4. bring the netdev up, inject an IPv4 packet through AF_PACKET,
 *      receive it on the peer UDP socket and validate [opcode][pid][data]
 *   5. send a crafted P_DATA_V2 frame from the peer, verify decrypt and
 *      delivery through the 0x89f0 stats ioctl
 *   6. send a control packet, verify read(2) yields [fd][len][payload]
 *   7. CHANGEMSS / CHANGEIVPROTO / GIDLE
 *   8. DEL, verify the netdev disappears
 *
 * Build (static, inside the guest or with a cross toolchain):
 *   cc -O2 -static -o ovpn_selftest ovpn_selftest.c
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <assert.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>

/* ---- exact UAPI copies (must match ovpn.h, static asserts below) ---- */
#define OVPN_IOC_ADD		0x41447301
#define OVPN_IOC_DEL		0x40047302
#define OVPN_IOC_CHANGEMSS	0x40087303
#define OVPN_IOC_CHANGEIVPROTO	0x400c7304
#define OVPN_IOC_GIDLE		0x400c7305
#define OVPN_DEV_IOC_STATS	0x89f0

struct ovpn_ioc_add {
	uint32_t fd;
	uint32_t flags;
	uint32_t auth;
	uint32_t cipher;
	uint8_t  mac[6];
	uint8_t  key_id;
	uint8_t  key_dir;
	uint32_t gateway;
	uint32_t ifindex;
	char     name[16];
	uint8_t  key[2][128];
	uint8_t  gateway6[16];
	uint32_t iv_proto;
} __attribute__((packed));

struct ovpn_ioc_mss { uint32_t id, mss; } __attribute__((packed));
struct ovpn_ioc_ivproto { uint32_t id, iv_proto, peer_id; } __attribute__((packed));
struct ovpn_ioc_gidle { uint32_t id, idle_tx, idle_rx; } __attribute__((packed));

struct ovpn_ioc_stats {
	uint32_t pad0, rx_bytes, pad1, rx_packets;
	uint32_t pad2[2];
	uint32_t tx_bytes, pad3, tx_packets;
	uint32_t pad4[2];
} __attribute__((packed));

_Static_assert(sizeof(struct ovpn_ioc_add) == 0x144, "add size");
_Static_assert(sizeof(struct ovpn_ioc_stats) == 0x2c, "stats size");

#define OVPN_CIPHER_NONE	0x80
#define OVPN_AUTH_NONE		0x04
#define OVPN_ADD_F_TAP		0x1
#define P_DATA_V2		9
#define P_ACK_V1		5

static int failures;

#define CHECK(cond, fmt, ...) do { \
	if (!(cond)) { \
		printf("FAIL: " fmt "\n", ##__VA_ARGS__); \
		failures++; \
	} else { \
		printf("PASS: " fmt "\n", ##__VA_ARGS__); \
	} \
} while (0)

static int stats_ioctl(const char *name, struct ovpn_ioc_stats *st)
{
	struct ifreq ifr;
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	int ret;

	if (s < 0)
		return -1;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	ifr.ifr_data = (void *)st;
	ret = ioctl(s, OVPN_DEV_IOC_STATS, &ifr);
	close(s);
	return ret;
}

static int set_up(const char *name)
{
	struct ifreq ifr;
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	int ret;

	if (s < 0)
		return -1;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(s, SIOCGIFFLAGS, &ifr) < 0)
		goto out;
	ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
	ret = ioctl(s, SIOCSIFFLAGS, &ifr);
	close(s);
	return ret;
out:
	close(s);
	return -1;
}

/* Send one IPv4/UDP frame through ndo_start_xmit via AF_PACKET/SOCK_RAW. */
static int inject_frame(int ifindex, const void *ip, size_t len)
{
	struct sockaddr_ll sll;
	int s, ret;

	s = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_IP));
	if (s < 0)
		return -1;
	memset(&sll, 0, sizeof(sll));
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_IP);
	sll.sll_ifindex = ifindex;
	ret = sendto(s, ip, len, 0, (struct sockaddr *)&sll, sizeof(sll));
	close(s);
	return ret;
}

/* Craft a minimal IPv4/UDP datagram carrying @payload. */
static size_t craft_ip_udp(uint8_t *buf, const void *payload, size_t plen)
{
	struct {
		uint8_t  vihl;
		uint8_t  tos;
		uint16_t tot_len;
		uint16_t id;
		uint16_t frag;
		uint8_t  ttl;
		uint8_t  proto;
		uint16_t csum;
		uint32_t saddr;
		uint32_t daddr;
	} __attribute__((packed)) *ip = (void *)buf;
	struct {
		uint16_t sport, dport, len, csum;
	} __attribute__((packed)) *udp = (void *)(buf + 20);

	memset(buf, 0, 28 + plen);
	ip->vihl = 0x45;
	ip->tot_len = htons(28 + plen);
	ip->ttl = 64;
	ip->proto = 17;
	ip->saddr = htonl(0x0a630001);	/* 10.99.0.1 */
	ip->daddr = htonl(0x0a630002);	/* 10.99.0.2 */
	{
		uint32_t sum = 0;
		int i;
		for (i = 0; i < 20; i += 2)
			sum += ((uint16_t)buf[i] << 8) | buf[i + 1];
		while (sum >> 16)
			sum = (sum & 0xffff) + (sum >> 16);
		ip->csum = htons(~sum);
	}
	udp->sport = htons(5555);
	udp->dport = htons(6666);
	udp->len = htons(8 + plen);
	memcpy(buf + 28, payload, plen);
	return 28 + plen;
}

int main(int argc, char **argv)
{
	struct ovpn_ioc_add add;
	struct ovpn_ioc_gidle gidle;
	struct ovpn_ioc_mss mss;
	struct ovpn_ioc_ivproto ivp;
	struct ovpn_ioc_stats st1, st2;
	struct sockaddr_in peer, local;
	socklen_t slen;
	int devfd, udp_k, udp_p, ifindex, i;
	char name[IFNAMSIZ];
	uint8_t frame[512], rbuf[1024];
	ssize_t n;

	setbuf(stdout, NULL);

	devfd = open("/dev/ovpn", O_RDWR);
	CHECK(devfd >= 0, "open /dev/ovpn (errno=%d)", errno);
	if (devfd < 0)
		return 1;

	/* Kernel-side socket: connected UDP, loopback peer. */
	udp_k = socket(AF_INET, SOCK_DGRAM, 0);
	assert(udp_k >= 0);
	memset(&local, 0, sizeof(local));
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	local.sin_port = 0;
	assert(bind(udp_k, (struct sockaddr *)&local, sizeof(local)) == 0);
	slen = sizeof(local);
	assert(getsockname(udp_k, (struct sockaddr *)&local, &slen) == 0);

	/* Peer socket. */
	udp_p = socket(AF_INET, SOCK_DGRAM, 0);
	assert(udp_p >= 0);
	memset(&peer, 0, sizeof(peer));
	peer.sin_family = AF_INET;
	peer.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	peer.sin_port = 0;
	assert(bind(udp_p, (struct sockaddr *)&peer, sizeof(peer)) == 0);
	slen = sizeof(peer);
	assert(getsockname(udp_p, (struct sockaddr *)&peer, &slen) == 0);
	assert(connect(udp_k, (struct sockaddr *)&peer, sizeof(peer)) == 0);

	memset(&add, 0, sizeof(add));
	add.fd = udp_k;
	add.flags = 0;			/* tun */
	add.auth = OVPN_AUTH_NONE;
	add.cipher = OVPN_CIPHER_NONE;
	add.mac[0] = 0x02; add.mac[5] = 0x01;
	add.key_id = 0;
	add.key_dir = 0;
	snprintf(add.name, sizeof(add.name), "ovpnst%d", getpid() & 0xff);
	memset(add.key[0], 0x11, sizeof(add.key[0]));
	memset(add.key[1], 0x22, sizeof(add.key[1]));
	add.iv_proto = 2;		/* P_DATA_V2 */

	i = ioctl(devfd, OVPN_IOC_ADD, &add);
	CHECK(i == 0, "OVPN_IOC_ADD (errno=%d)", errno);
	if (i)
		return 1;
	printf("INFO: name=%s gateway=%08x ifindex=%u iv_proto=%u\n",
	       add.name, ntohl(add.gateway), add.ifindex, add.iv_proto);

	strncpy(name, add.name, IFNAMSIZ - 1);
	ifindex = if_nametoindex(name);
	CHECK(ifindex > 0, "netdev %s exists (ifindex=%d)", name, ifindex);

	i = set_up(name);
	CHECK(i == 0, "netdev up");

	/* 4. TX path: inject an IPv4/UDP frame, receive it on the peer. */
	n = craft_ip_udp(frame, "TX-PAYLOAD", 10);
	i = inject_frame(ifindex, frame, n);
	CHECK(i == (int)n, "AF_PACKET inject through ndo_start_xmit (%zd)", n);

	{
		struct pollfd pfd = { .fd = udp_p, .events = POLLIN };

		i = poll(&pfd, 1, 2000);
		CHECK(i == 1, "peer received tunnel packet");
		if (i == 1) {
			ssize_t r = recv(udp_p, rbuf, sizeof(rbuf), 0);

			CHECK(r > 4, "tunnel packet length %zd", r);
			if (r > 4) {
				/* cipher none: [opcode|peerid 4B][pid 4B][L3 frame] */
				uint8_t op = rbuf[0] >> 3;
				uint8_t keyid = rbuf[0] & 7;

				printf("INFO: tx opcode=%u keyid=%u pid=%02x%02x%02x%02x\n",
				       op, keyid, rbuf[4], rbuf[5], rbuf[6], rbuf[7]);
				CHECK(op == P_DATA_V2, "P_DATA_V2 opcode");
				CHECK(r > 8 + 28 && rbuf[8] == 0x45,
				      "tunnel carries the IPv4 datagram");
				CHECK(r > 8 + 28 &&
				      !memcmp(rbuf + 8 + 28, "TX-PAYLOAD", 10),
				      "payload round-trip (offset %u)",
				      (unsigned)(8 + 28));
			}
		}
	}

	/* 5. RX path: craft P_DATA_V2 from the peer, expect decrypt + stats. */
	memset(&st1, 0, sizeof(st1));
	i = stats_ioctl(name, &st1);
	CHECK(i == 0, "stats ioctl before rx (errno=%d)", errno);

	{
		uint8_t pkt[128];
		uint32_t pid = htonl(1);
		const char *msg = "RX-PAYLOAD";
		size_t off = 0;

		/* P_DATA_V2 header: opcode 9 | keyid 0, peer id 0 */
		pkt[off++] = (P_DATA_V2 << 3) | 0x00;
		pkt[off++] = 0; pkt[off++] = 0; pkt[off++] = 0;
		memcpy(pkt + off, &pid, 4); off += 4;
		/* cipher none: no tag, ciphertext == pid + plaintext */
		memcpy(pkt + off, msg, strlen(msg)); off += strlen(msg);
		/* The kernel owns udp_k; peer->kernel traffic must target the
		 * kernel socket s bound address (local), not the peer address. */
		i = sendto(udp_p, pkt, off, 0, (struct sockaddr *)&local,
			   sizeof(local));
		CHECK(i == (int)off, "peer sent crafted P_DATA_V2 (%zu)", off);
	}

	memset(&st2, 0, sizeof(st2));
	for (i = 0; i < 20; i++) {
		usleep(100000);
		if (stats_ioctl(name, &st2) != 0)
			continue;
		if (st2.rx_packets != st1.rx_packets)
			break;
	}
	printf("INFO: rx stats rx_packets=%u rx_bytes=%u tx_packets=%u tx_bytes=%u\n",
	       st2.rx_packets, st2.rx_bytes, st2.tx_packets, st2.tx_bytes);
	CHECK(st2.rx_packets == st1.rx_packets + 1,
	      "rx_packets %u -> %u", st1.rx_packets, st2.rx_packets);
	CHECK(st2.rx_bytes >= st1.rx_bytes + 10,
	      "rx_bytes %u -> %u", st1.rx_bytes, st2.rx_bytes);

	/* 6. Control path: opcode 5 must be readable on /dev/ovpn. */
	{
		uint8_t ctl[64];

		memset(ctl, 0x5a, sizeof(ctl));
		ctl[0] = (P_ACK_V1 << 3) | 0;
		i = sendto(udp_p, ctl, sizeof(ctl), 0,
			   (struct sockaddr *)&local, sizeof(local));
		CHECK(i == (int)sizeof(ctl), "peer sent control packet");
	}
	{
		struct pollfd pfd = { .fd = devfd, .events = POLLIN };

		i = poll(&pfd, 1, 2000);
		CHECK(i == 1, "/dev/ovpn poll readable");
		if (i == 1) {
			uint32_t id;
			uint16_t len;

			n = read(devfd, rbuf, sizeof(rbuf));
			CHECK(n >= 6, "read returned %zd", n);
			if (n >= 6) {
				memcpy(&id, rbuf, 4);
				memcpy(&len, rbuf + 4, 2);
				len = ntohs(len);
				CHECK(id == (uint32_t)udp_k,
				      "session id %u", id);
				CHECK(len == 64 && n == 70,
				      "control framing len=%u read=%zd",
				      len, n);
			}
		}
	}

	/* 7. MSS / IV_PROTO / GIDLE. */
	mss.id = udp_k;
	mss.mss = 1360;
	CHECK(ioctl(devfd, OVPN_IOC_CHANGEMSS, &mss) == 0, "CHANGEMSS");

	ivp.id = udp_k;
	ivp.iv_proto = 2;
	ivp.peer_id = 7;
	CHECK(ioctl(devfd, OVPN_IOC_CHANGEIVPROTO, &ivp) == 0, "CHANGEIVPROTO");

	memset(&gidle, 0, sizeof(gidle));
	gidle.id = udp_k;
	CHECK(ioctl(devfd, OVPN_IOC_GIDLE, &gidle) == 0, "GIDLE");
	printf("INFO: idle tx=%u rx=%u centiseconds\n", gidle.idle_tx,
	       gidle.idle_rx);

	/* 8. DEL and cleanup. */
	CHECK(ioctl(devfd, OVPN_IOC_DEL, udp_k) == 0, "OVPN_IOC_DEL");
	usleep(200000);
	CHECK(if_nametoindex(name) == 0, "netdev removed");

	close(udp_k);
	close(udp_p);
	close(devfd);

	printf("%s: %d failure(s)\n", failures ? "RESULT FAIL" : "RESULT PASS",
	       failures);
	return failures ? 1 : 0;
}
