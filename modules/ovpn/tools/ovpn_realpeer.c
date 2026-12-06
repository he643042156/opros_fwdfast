// SPDX-License-Identifier: GPL-2.0
/*
 * ovpn_realpeer.c - QEMU /init harness: real-cipher data-channel validation
 * for the recovered ovpn.ko against OpenVPN 2.4.7 wire semantics.
 *
 * The program is PID 1 inside a minimal initramfs:
 *   - mounts devtmpfs/proc/sysfs, loads /ovpn.ko via finit_module
 *   - for each round: opens /dev/ovpn, creates a connected UDP socket pair,
 *     OVPN_IOC_ADD with controlled 256-byte key material, brings the
 *     ovpn-out netdev up, then:
 *       TX: injects an IPv4/UDP frame through ndo_start_xmit, receives the
 *           encrypted datagram on the peer socket and decrypts it with an
 *           OpenVPN-2.4.7-faithful implementation (AES-256-CBC + HMAC-SHA256
 *           or AES-256-GCM, P_DATA_V2 framing, 4-byte packet id).
 *       RX: constructs an OpenVPN-2.4.7 data frame with the peer key,
 *           sends it to the kernel socket and checks the module decrypts and
 *           delivers it (0x89f0 rx counters).
 *
 * Key material: ADD.key[2][128]; per 128-byte half:
 *   [0x00..0x3f] cipher key (first 16/24/32 used)
 *   [0x40..0x7f] auth key / GCM salt (first 8 bytes = AEAD implicit IV)
 * key_dir=1 -> module RX half0 / TX half1 (OpenVPN client/inverse),
 * key_dir=0 -> module RX half1 / TX half0 (OpenVPN server/normal).
 *
 * Reference: OpenVPN 2.4.7 src/openvpn/crypto.c openvpn_encrypt_v1 /
 * openvpn_encrypt_aead / openvpn_decrypt_v1 / openvpn_decrypt_aead and
 * ssl.c tls_prepend_opcode_v2 / tls_pre_decrypt (AAD = 4-byte header + pid
 * for P_DATA_V2; pid only for P_DATA_V1).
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
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

/* ------------------------------------------------------------------ */
/* UAPI (must match $R/ovpn/ovpn.h)                                    */
/* ------------------------------------------------------------------ */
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
struct ovpn_ioc_stats {
	uint32_t pad0, rx_bytes, pad1, rx_packets;
	uint32_t pad2[2];
	uint32_t tx_bytes, pad3, tx_packets;
	uint32_t pad4[2];
} __attribute__((packed));

_Static_assert(sizeof(struct ovpn_ioc_add) == 0x144, "add size");
_Static_assert(sizeof(struct ovpn_ioc_stats) == 0x2c, "stats size");

#define C_NONE		0x80
#define C_AES256CBC	0x08
#define C_AES256GCM	0x40
#define A_NONE		0x04
#define A_SHA256	0x08

#define P_DATA_V2	9
#define P_DATA_V1	6

static int fails, passes;

#define OK(cond, fmt, ...) do { \
	if (cond) { passes++; printf("PASS: " fmt "\n", ##__VA_ARGS__); } \
	else { fails++; printf("FAIL: " fmt "\n", ##__VA_ARGS__); } \
} while (0)

static void hexdump(const char *tag, const uint8_t *p, int n)
{
	int i;

	printf("  %s (%d):", tag, n);
	for (i = 0; i < n && i < 80; i++)
		printf(" %02x", p[i]);
	if (n > 80)
		printf(" ...");
	printf("\n");
}

/* ------------------------------------------------------------------ */
/* Crypto helpers (OpenSSL, exact OpenVPN 2.4.7 semantics)             */
/* ------------------------------------------------------------------ */

static int hmac_sha256(const uint8_t *key, int keylen,
		       const uint8_t *data, int len, uint8_t out[32])
{
	unsigned int outlen = 0;

	if (!HMAC(EVP_sha256(), key, keylen, data, len, out, &outlen))
		return -1;
	return outlen == 32 ? 0 : -1;
}

static int aes_cbc_crypt(const uint8_t *key, const uint8_t *iv,
			 const uint8_t *in, int len, uint8_t *out, int enc)
{
	EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
	int n1 = 0, n2 = 0, ret = -1;

	if (!c)
		return -1;
	if (enc ? !EVP_EncryptInit_ex(c, EVP_aes_256_cbc(), NULL, key, iv)
		: !EVP_DecryptInit_ex(c, EVP_aes_256_cbc(), NULL, key, iv))
		goto out;
	EVP_CIPHER_CTX_set_padding(c, 0);
	if (enc ? !EVP_EncryptUpdate(c, out, &n1, in, len)
		: !EVP_DecryptUpdate(c, out, &n1, in, len))
		goto out;
	if (enc ? !EVP_EncryptFinal_ex(c, out + n1, &n2)
		: !EVP_DecryptFinal_ex(c, out + n1, &n2))
		goto out;
	ret = n1 + n2;
out:
	EVP_CIPHER_CTX_free(c);
	return ret;
}

static int aes_gcm_encrypt(const uint8_t *key, const uint8_t *iv12,
			   const uint8_t *aad, int aadlen,
			   const uint8_t *pt, int ptlen,
			   uint8_t *ct, uint8_t tag[16])
{
	EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
	int n = 0, m = 0, ret = -1;

	if (!c)
		return -1;
	if (!EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL))
		goto out;
	if (!EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, NULL))
		goto out;
	if (!EVP_EncryptInit_ex(c, NULL, NULL, key, iv12))
		goto out;
	if (aadlen && !EVP_EncryptUpdate(c, NULL, &n, aad, aadlen))
		goto out;
	if (!EVP_EncryptUpdate(c, ct, &n, pt, ptlen))
		goto out;
	if (!EVP_EncryptFinal_ex(c, ct + n, &m))
		goto out;
	if (!EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag))
		goto out;
	ret = n + m;
out:
	EVP_CIPHER_CTX_free(c);
	return ret;
}

static int aes_gcm_decrypt(const uint8_t *key, const uint8_t *iv12,
			   const uint8_t *aad, int aadlen,
			   const uint8_t *ct, int ctlen,
			   const uint8_t tag[16], uint8_t *pt)
{
	EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
	int n = 0, m = 0, ret = -1;

	if (!c)
		return -1;
	if (!EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL))
		goto out;
	if (!EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, NULL))
		goto out;
	if (!EVP_DecryptInit_ex(c, NULL, NULL, key, iv12))
		goto out;
	if (aadlen && !EVP_DecryptUpdate(c, NULL, &n, aad, aadlen))
		goto out;
	if (!EVP_DecryptUpdate(c, pt, &n, ct, ctlen))
		goto out;
	if (!EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, (void *)tag))
		goto out;
	if (EVP_DecryptFinal_ex(c, pt + n, &m) <= 0)
		goto out;	/* tag mismatch */
	ret = n + m;
out:
	EVP_CIPHER_CTX_free(c);
	return ret;
}

/* ------------------------------------------------------------------ */
/* Netdev helpers                                                      */
/* ------------------------------------------------------------------ */

static int set_if_up(const char *name)
{
	struct ifreq ifr;
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	int ret;

	if (s < 0)
		return -1;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(s, SIOCGIFFLAGS, &ifr) < 0) {
		close(s);
		return -1;
	}
	ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
	ret = ioctl(s, SIOCSIFFLAGS, &ifr);
	close(s);
	return ret;
}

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

static void drain_peer(int fd)
{
	uint8_t tmp[4096];

	while (recv(fd, tmp, sizeof(tmp), MSG_DONTWAIT) > 0)
		;
}

static void disable_ipv6(void)
{
	const char *p;
	int fd;

	p = "/proc/sys/net/ipv6/conf/all/disable_ipv6";
	fd = open(p, O_WRONLY);
	if (fd >= 0) {
		write(fd, "1", 1);
		close(fd);
	}
	p = "/proc/sys/net/ipv6/conf/default/disable_ipv6";
	fd = open(p, O_WRONLY);
	if (fd >= 0) {
		write(fd, "1", 1);
		close(fd);
	}
}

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

/* Minimal IPv4/UDP datagram with a per-packet marker. */
static size_t craft_ip_udp(uint8_t *buf, uint32_t marker, size_t plen)
{
	struct {
		uint8_t vihl, tos; uint16_t tot_len, id, frag;
		uint8_t ttl, proto; uint16_t csum;
		uint32_t saddr, daddr;
	} __attribute__((packed)) *ip = (void *)buf;
	struct { uint16_t sport, dport, len, csum; } __attribute__((packed)) *udp;

	if (plen < 8)
		plen = 8;
	memset(buf, 0, 28 + plen);
	ip->vihl = 0x45;
	ip->tot_len = htons(28 + plen);
	ip->ttl = 64;
	ip->proto = 17;
	ip->saddr = htonl(0x0a630001);
	ip->daddr = htonl(0x0a630002);
	{
		uint32_t sum = 0;
		int i;

		for (i = 0; i < 20; i += 2)
			sum += ((uint16_t)buf[i] << 8) | buf[i + 1];
		while (sum >> 16)
			sum = (sum & 0xffff) + (sum >> 16);
		ip->csum = htons(~sum);
	}
	udp = (void *)(buf + 20);
	udp->sport = htons(5555);
	udp->dport = htons(6666);
	udp->len = htons(8 + plen);
	memcpy(buf + 28, "OVPN-REALPEER-MARKER", 20);
	memcpy(buf + 28 + 20, &marker, 4);
	return 28 + plen;
}

/* ------------------------------------------------------------------ */
/* OpenVPN 2.4.7 peer implementation                                   */
/* ------------------------------------------------------------------ */

/*
 * Decrypt one data frame as OpenVPN 2.4.7 would:
 *   CBC (P_DATA_V2): [hdr 4][HMAC 32][IV 16][AES-CBC(pid||payload||pad)]
 *                    HMAC-SHA256 covers IV||ciphertext
 *   GCM (P_DATA_V2): [hdr 4][pid 4][tag 16][ciphertext]
 *                    AAD = hdr||pid, nonce = pid||implicit_iv8
 * key: 128-byte key half the *sender* used for encryption.
 * Returns 0 and sets *pid/*outlen on success; negative on failure with a
 * reason printed.
 */
enum { M_NULL, M_CBC, M_GCM };

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}

static int peer_decrypt(const uint8_t *key, int mode,
			const uint8_t *wire, int wlen,
			uint8_t *out, int *outlen, uint32_t *pid)
{
	const uint8_t *cipher_key = key;
	const uint8_t *auth_key = key + 0x40;
	const uint8_t *salt = key + 0x40;

	if (wlen < 8)
		return -1;

	if (wire[0] >> 3 != P_DATA_V2) {
		printf("  peer: bad opcode %u\n", wire[0] >> 3);
		return -1;
	}
	if (wire[0] & 7) {
		printf("  peer: unexpected key id %u\n", wire[0] & 7);
		return -1;
	}

	if (mode == M_NULL) {
		*pid = be32(wire + 4);
		*outlen = wlen - 8;
		memcpy(out, wire + 8, wlen - 8);
		return 0;
	}

	if (mode == M_CBC) {
		int authlen = 32, ivlen = 16;
		int ctlen = wlen - 4 - authlen - ivlen;
		uint8_t mac[32], iv[16];
		int n;

		if (ctlen <= 0 || (ctlen & 15)) {
			printf("  peer: bad CBC ct length %d (wlen %d)\n", ctlen, wlen);
			return -1;
		}
		if (hmac_sha256(auth_key, authlen, wire + 4 + authlen,
				wlen - 4 - authlen, mac)) {
			printf("  peer: HMAC compute failed\n");
			return -1;
		}
		if (memcmp(mac, wire + 4, authlen)) {
			printf("  peer: HMAC mismatch\n");
			hexdump("wire hmac", wire + 4, authlen);
			hexdump("calc hmac", mac, authlen);
			return -1;
		}
		memcpy(iv, wire + 4 + authlen, ivlen);
		n = aes_cbc_crypt(cipher_key, iv, wire + 4 + authlen + ivlen,
				  ctlen, out, 0);
		if (n != ctlen) {
			printf("  peer: CBC decrypt failed (%d)\n", n);
			return -1;
		}
		/* PKCS#7: last byte = pad length, 1..16, all pad bytes equal */
		{
			int pad = out[ctlen - 1];
			int i;

			if (pad < 1 || pad > 16) {
				printf("  peer: bad PKCS#7 pad %d\n", pad);
				return -1;
			}
			for (i = 0; i < pad; i++) {
				if (out[ctlen - 1 - i] != pad) {
					printf("  peer: inconsistent PKCS#7 pad\n");
					return -1;
				}
			}
			ctlen -= pad;
		}
		if (ctlen < 4) {
			printf("  peer: plaintext too short %d\n", ctlen);
			return -1;
		}
		*pid = ((uint32_t)out[0] << 24) | ((uint32_t)out[1] << 16) |
		       ((uint32_t)out[2] << 8) | out[3];
		memmove(out, out + 4, ctlen - 4);
		*outlen = ctlen - 4;
		return 0;
	} else {
		int taglen = 16;
		int ctlen = wlen - 4 - 4 - taglen;
		uint8_t iv[12];
		int n;

		if (ctlen < 0) {
			printf("  peer: bad GCM ct length %d\n", ctlen);
			return -1;
		}
		memcpy(iv, wire + 4, 4);	/* pid */
		memcpy(iv + 4, salt, 8);
		*pid = ((uint32_t)wire[4] << 24) | ((uint32_t)wire[5] << 16) |
		       ((uint32_t)wire[6] << 8) | wire[7];
		n = aes_gcm_decrypt(cipher_key, iv, wire, 8,
				    wire + 8 + taglen, ctlen,
				    wire + 8, out);
		if (n != ctlen) {
			printf("  peer: GCM tag mismatch (n=%d ctlen=%d)\n", n, ctlen);
			hexdump("wire tag", wire + 8, taglen);
			return -1;
		}
		*outlen = ctlen;
		return 0;
	}
}

/*
 * Encrypt one data frame exactly as OpenVPN 2.4.7 openvpn_encrypt_v2/v1:
 *   CBC: [hdr 4][HMAC 32][IV 16][ct]  ct = AES(pid||payload||PKCS#7 pad)
 *   GCM: [hdr 4][pid 4][tag 16][ct]   AAD = hdr||pid
 * key: 128-byte key half; peer_id must be 0 here.
 */
static int peer_encrypt(const uint8_t *key, int mode, uint32_t pid,
			const uint8_t *pt, int ptlen, uint8_t *wire)
{
	const uint8_t *cipher_key = key;
	const uint8_t *auth_key = key + 0x40;
	const uint8_t *salt = key + 0x40;
	uint32_t pid_be = htonl(pid);
	uint8_t hdr[4] = { (P_DATA_V2 << 3) | 0, 0, 0, 0 };
	int off = 0;

	memcpy(wire, hdr, 4);
	off = 4;

	if (mode == M_NULL) {
		memcpy(wire + 4, &pid_be, 4);
		memcpy(wire + 8, pt, ptlen);
		return 8 + ptlen;
	}

	if (mode == M_CBC) {
		int ivlen = 16, pad, ptot, ctlen, n;
		uint8_t iv[16], mac[32];
		uint8_t tmp[4096];

		pad = 16 - ((ptlen + 4) & 15);
		ptot = 4 + ptlen + pad;
		memcpy(tmp, &pid_be, 4);	/* network order as on the wire */
		memcpy(tmp + 4, pt, ptlen);
		memset(tmp + 4 + ptlen, pad, pad);
		RAND_bytes(iv, ivlen);
		n = aes_cbc_crypt(cipher_key, iv, tmp, ptot,
				  wire + off + 32 + ivlen, 1);
		if (n != ptot) {
			printf("  peer: CBC encrypt failed\n");
			return -1;
		}
		ctlen = n;
		/* IV must be in place before the HMAC over IV||ciphertext */
		memcpy(wire + off + 32, iv, ivlen);
		if (hmac_sha256(auth_key, 32, wire + off + 32,
				ivlen + ctlen, mac)) {
			printf("  peer: HMAC compute failed\n");
			return -1;
		}
		memcpy(wire + off, mac, 32);
		return off + 32 + ivlen + ctlen;
	} else {
		uint8_t iv[12], tag[16];
		int n;

		memcpy(wire + off, &pid_be, 4);
		memcpy(iv, &pid_be, 4);
		memcpy(iv + 4, salt, 8);
		n = aes_gcm_encrypt(cipher_key, iv, wire, 8, pt, ptlen,
				    wire + off + 4 + 16, tag);
		if (n != ptlen) {
			printf("  peer: GCM encrypt failed\n");
			return -1;
		}
		memcpy(wire + off + 4, tag, 16);
		return off + 4 + 16 + ptlen;
	}
}

/* ------------------------------------------------------------------ */
/* Rounds                                                              */
/* ------------------------------------------------------------------ */

static int make_key_halves(uint8_t k[2][128])
{
	int h, i;

	for (h = 0; h < 2; h++)
		for (i = 0; i < 128; i++)
			k[h][i] = (uint8_t)((h ? 0xa5 : 0x5a) ^ (i * 7 + 0x31));
	return 0;
}

struct round_cfg {
	const char *tag;
	uint32_t cipher;
	uint32_t auth;
	int gcm;
	uint8_t key_dir;
	uint32_t iv_proto;
	int add_ivproto;	/* 1: iv_proto in ADD; 0: CHANGEIVPROTO */
	int payload_len;
	int ntx;
	int nrx;
};

static int run_round(const struct round_cfg *rc)
{
	struct ovpn_ioc_add add;
	struct ovpn_ioc_ivproto ivp;
	struct ovpn_ioc_stats s0, s1;
	struct sockaddr_in local, peer;
	socklen_t slen;
	uint8_t keys[2][128];
	uint8_t payload[512], wire[2048], plain[2048];
	uint8_t *txkey, *rxkey;
	int devfd = -1, udp_k = -1, udp_p = -1, ifindex = -1;
	char name[IFNAMSIZ];
	int i, ret, round_fail0 = fails;
	int mode = (rc->cipher == C_NONE) ? M_NULL :
		   (rc->gcm ? M_GCM : M_CBC);

	setbuf(stdout, NULL);
	printf("\n=== ROUND %s: cipher=0x%02x auth=0x%02x mode=%d key_dir=%u "
	       "iv_proto=%u payload=%d ===\n", rc->tag, rc->cipher, rc->auth,
	       mode, rc->key_dir, rc->iv_proto, rc->payload_len);

	make_key_halves(keys);
	/* module RX key half / peer TX key half */
	rxkey = rc->key_dir ? keys[0] : keys[1];
	/* module TX key half / peer RX key half */
	txkey = rc->key_dir ? keys[1] : keys[0];

	devfd = open("/dev/ovpn", O_RDWR);
	OK(devfd >= 0, "%s: open /dev/ovpn (errno=%d)", rc->tag, errno);
	if (devfd < 0)
		goto out;

	udp_k = socket(AF_INET, SOCK_DGRAM, 0);
	udp_p = socket(AF_INET, SOCK_DGRAM, 0);
	if (udp_k < 0 || udp_p < 0) {
		OK(0, "%s: socket()", rc->tag);
		goto out;
	}
	memset(&local, 0, sizeof(local));
	local.sin_family = AF_INET;
	local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(udp_k, (struct sockaddr *)&local, sizeof(local)) < 0) {
		OK(0, "%s: bind kernel sock", rc->tag);
		goto out;
	}
	slen = sizeof(local);
	getsockname(udp_k, (struct sockaddr *)&local, &slen);
	memset(&peer, 0, sizeof(peer));
	peer.sin_family = AF_INET;
	peer.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(udp_p, (struct sockaddr *)&peer, sizeof(peer)) < 0) {
		OK(0, "%s: bind peer sock", rc->tag);
		goto out;
	}
	slen = sizeof(peer);
	getsockname(udp_p, (struct sockaddr *)&peer, &slen);
	if (connect(udp_k, (struct sockaddr *)&peer, sizeof(peer)) < 0) {
		OK(0, "%s: connect kernel sock", rc->tag);
		goto out;
	}

	memset(&add, 0, sizeof(add));
	add.fd = udp_k;
	add.flags = 0;
	add.auth = rc->auth;
	add.cipher = rc->cipher;
	add.mac[0] = 0x02;
	add.mac[5] = 0x01;
	add.key_id = 0;
	add.key_dir = rc->key_dir;
	memcpy(add.key, keys, sizeof(keys));
	add.iv_proto = rc->add_ivproto ? rc->iv_proto : 0;
	snprintf(add.name, sizeof(add.name), "ovr%u%u", rc->key_dir,
		 rc->cipher & 0xff);

	ret = ioctl(devfd, OVPN_IOC_ADD, &add);
	OK(ret == 0, "%s: OVPN_IOC_ADD rc=%d errno=%d name=%s", rc->tag,
	   ret, errno, add.name);
	if (ret)
		goto out;
	strncpy(name, add.name, IFNAMSIZ - 1);
	ifindex = if_nametoindex(name);
	OK(ifindex > 0, "%s: netdev %s exists", rc->tag, name);
	if (!ifindex)
		goto out;

	if (!rc->add_ivproto) {
		memset(&ivp, 0, sizeof(ivp));
		ivp.id = udp_k;
		ivp.iv_proto = rc->iv_proto;
		ivp.peer_id = 0;
		ret = ioctl(devfd, OVPN_IOC_CHANGEIVPROTO, &ivp);
		OK(ret == 0, "%s: CHANGEIVPROTO iv_proto=%u peer_id=0 rc=%d",
		   rc->tag, rc->iv_proto, ret);
	}
	OK(set_if_up(name) == 0, "%s: netdev up", rc->tag);
	usleep(300000);
	drain_peer(udp_p);	/* discard any stack-generated frames (DAD/MLD) */

	/* ---------------- TX path ---------------- */
	for (i = 0; i < rc->ntx; i++) {
		struct pollfd pfd = { .fd = udp_p, .events = POLLIN };
		uint32_t got_pid = 0;
		int plen, wlen, outlen = 0, n, tries, found = 0;
		int first_blk_bad = 0;

		plen = (int)craft_ip_udp(payload, 0x51550000u + i,
					 rc->payload_len);
		n = inject_frame(ifindex, payload, plen);
		OK(n == plen, "%s tx%d: inject %d B rc=%d", rc->tag, i, plen, n);
		if (n != plen)
			continue;

		for (tries = 0; tries < 12 && !found; tries++) {
			ret = poll(&pfd, 1, 3000);
			if (ret != 1)
				break;
			wlen = recv(udp_p, wire, sizeof(wire), 0);
			if (wlen <= 0)
				break;
			printf("  tx%d frame[%d] len=%d\n", i, tries, wlen);
			hexdump("wire", wire, wlen < 64 ? wlen : 64);
			if (mode == M_CBC)
				printf("  CBC hmac=%02x%02x iv=%02x%02x\n",
				       wire[4], wire[5], wire[36], wire[37]);
			else if (mode == M_GCM)
				printf("  GCM header=%02x%02x%02x%02x "
				       "pid=%08x\n", wire[0], wire[1],
				       wire[2], wire[3], be32(wire + 4));

			ret = peer_decrypt(txkey, mode, wire, wlen, plain,
					   &outlen, &got_pid);
			if (ret) {
				printf("  tx%d frame[%d]: peer decrypt FAILED\n",
				       i, tries);
				continue;
			}
			printf("  tx%d frame[%d]: decrypt ok pid=%u len=%d\n",
			       i, tries, got_pid, outlen);
			if (outlen == plen && !memcmp(plain, payload, plen)) {
				found = 1;
				break;
			}
			if (outlen == plen && plen > 16 &&
			    !memcmp(plain + 16, payload + 16, plen - 16)) {
				first_blk_bad = 1;
				printf("  tx%d frame[%d]: first 16 B differ but "
				       "rest matches -> encryption IV != wire "
				       "IV (CBC IV alias defect)\n", i, tries);
			} else {
				printf("  tx%d frame[%d]: not our injected "
				       "frame\n", i, tries);
				hexdump("plain", plain,
					outlen < 64 ? outlen : 64);
			}
		}
		OK(found, "%s tx%d: peer OpenVPN-2.4.7 decrypt+payload match",
		   rc->tag, i);
		if (first_blk_bad)
			printf("  DIAG tx%d: CBC first-block corruption\n", i);
	}

	/* ---------------- RX path ---------------- */
	for (i = 0; i < rc->nrx; i++) {
		uint32_t pid = 0x1000 + i;
		int plen, wlen, j, got = 0;

		plen = (int)craft_ip_udp(payload, 0x52520000u + i,
					 rc->payload_len);
		wlen = peer_encrypt(rxkey, mode, pid, payload, plen, wire);
		OK(wlen > 0, "%s rx%d: peer frame built (%d B)", rc->tag, i, wlen);
		if (wlen <= 0)
			continue;
		hexdump("rx wire", wire, wlen < 64 ? wlen : 64);
		{
			uint32_t check_pid = 0;
			int check_len = 0;

			ret = peer_decrypt(rxkey, mode, wire, wlen, plain,
					   &check_len, &check_pid);
			printf("  selfcheck: ret=%d pid=%08x want=%08x len=%d "
			       "want=%d cmp=%d\n", ret, check_pid, pid,
			       check_len, plen,
			       (check_len == plen) ?
			       memcmp(plain, payload, plen) : -999);
			OK(ret == 0 && check_pid == pid && check_len == plen &&
			   !memcmp(plain, payload, plen),
			   "%s rx%d: crafted frame self-check per OpenVPN "
			   "2.4.7 semantics", rc->tag, i);
		}

		memset(&s0, 0, sizeof(s0));
		if (stats_ioctl(name, &s0))
			printf("  rx%d: stats before failed (errno=%d)\n", i, errno);

		ret = sendto(udp_p, wire, wlen, 0, (struct sockaddr *)&local,
			     sizeof(local));
		OK(ret == wlen, "%s rx%d: sendto kernel sock (%d)", rc->tag, i, ret);
		if (ret != wlen)
			continue;

		for (j = 0; j < 40; j++) {
			usleep(50000);
			memset(&s1, 0, sizeof(s1));
			if (stats_ioctl(name, &s1))
				continue;
			if (s1.rx_packets != s0.rx_packets) {
				got = 1;
				break;
			}
		}
		OK(got && s1.rx_packets == s0.rx_packets + 1,
		   "%s rx%d: module delivered (rx_packets %u -> %u)",
		   rc->tag, i, s0.rx_packets, s1.rx_packets);
		OK(s1.rx_bytes == s0.rx_bytes + (uint32_t)plen,
		   "%s rx%d: rx_bytes %u -> %u (expected +%d)", rc->tag, i,
		   s0.rx_bytes, s1.rx_bytes, plen);
	}

	OK(ioctl(devfd, OVPN_IOC_DEL, udp_k) == 0, "%s: DEL", rc->tag);
	usleep(200000);
	OK(if_nametoindex(name) == 0, "%s: netdev removed", rc->tag);

out:
	if (udp_k >= 0)
		close(udp_k);
	if (udp_p >= 0)
		close(udp_p);
	if (devfd >= 0)
		close(devfd);
	printf("--- round %s: %s (%d new failures) ---\n", rc->tag,
	       fails == round_fail0 ? "PASS" : "FAIL", fails - round_fail0);
	return fails == round_fail0 ? 0 : -1;
}

static int load_module(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long rc;

	if (fd < 0) {
		printf("FAIL: open %s errno=%d\n", path, errno);
		return -1;
	}
	rc = syscall(__NR_finit_module, fd, "", 0);
	close(fd);
	printf("%s: finit_module(%s) rc=%ld errno=%d\n",
	       rc == 0 ? "PASS" : "FAIL", path, rc, errno);
	return rc == 0 ? 0 : -1;
}

int main(void)
{
	struct round_cfg rounds[] = {
		/* harness sanity: null crypto, exactly the selftest layout */
		{ "nullv2", C_NONE, A_NONE, 0, 1, 2, 0, 84, 2, 2 },
		/* board configuration: client, IV_PROTO=2, CBC then GCM */
		{ "cbc-cli", C_AES256CBC, A_SHA256, 0, 1, 2, 0, 84, 2, 2 },
		{ "gcm-cli", C_AES256GCM, A_NONE, 1, 1, 2, 0, 84, 2, 2 },
		/* extra lengths to exercise CBC padding */
		{ "cbc-len100", C_AES256CBC, A_SHA256, 0, 1, 2, 0, 100, 1, 1 },
		{ "cbc-len128", C_AES256CBC, A_SHA256, 0, 1, 2, 0, 128, 1, 1 },
		{ "gcm-len128", C_AES256GCM, A_NONE, 1, 1, 2, 0, 128, 1, 1 },
		/* server role (key_dir=0), mirroring the direction mapping */
		{ "cbc-srv", C_AES256CBC, A_SHA256, 0, 0, 2, 0, 84, 1, 1 },
		{ "gcm-srv", C_AES256GCM, A_NONE, 1, 0, 2, 0, 84, 1, 1 },
	};
	unsigned int i;

	setbuf(stdout, NULL);
	printf("ovpn_realpeer: OpenVPN 2.4.7 data-channel validator\n");

	mount("devtmpfs", "/dev", "devtmpfs", 0, NULL);
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	disable_ipv6();		/* no stack-generated IPv6 frames on ovpn-out */

	if (load_module("/ovpn.ko"))
		goto done;

	if (set_if_up("lo"))
		printf("WARN: could not bring lo up (errno=%d)\n", errno);

	for (i = 0; i < sizeof(rounds) / sizeof(rounds[0]); i++)
		run_round(&rounds[i]);

	/* Delivered null-crypto UAPI selftest must still pass. */
	if (access("/ovpn_selftest", X_OK) == 0) {
		pid_t p = fork();
		int st = 0;

		if (p == 0) {
			execl("/ovpn_selftest", "ovpn_selftest", NULL);
			_exit(127);
		}
		if (p > 0) {
			waitpid(p, &st, 0);
			if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
				passes++;
				printf("PASS: delivered ovpn_selftest "
				       "(null crypto) exit=0\n");
			} else {
				fails++;
				printf("FAIL: delivered ovpn_selftest exit=%d\n",
				       WIFEXITED(st) ? WEXITSTATUS(st) : -1);
			}
		}
	} else {
		printf("INFO: /ovpn_selftest not present\n");
	}

done:
	printf("\nRESULT %s: %d pass, %d failure(s)\n",
	       fails ? "FAIL" : "PASS", passes, fails);
	sync();
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
	return fails ? 1 : 0;
}
