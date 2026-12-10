// SPDX-License-Identifier: GPL-2.0
/*
 * xt_tls - netfilter "tls" match (TLS ClientHello SNI host matcher),
 * recovered from the official RouterOS 7.26beta7 vendor module.
 *
 * Recovery basis (R-01 / S-7):
 *   - official binary: /lib/modules/5.6.3/net/netfilter/xt_tls.ko
 *     sha256 12387cff8346350d2d1032f8ee77d6952424123a7b331fea711c86748c620198
 *   - REA corpus: work/module/xt_tls (Ghidra 12.2)
 *     tls_check/glob@0x100304, tls_mt@0x10044c, init_module@0x100708
 *   - registration struct @0x100738: name "tls", revision 0,
 *     matchsize 0x100, usersize 0, hooks 0, family NFPROTO_UNSPEC.
 *   - net userspace use (REA): nova/bin/net FUN_000a96c0@0xa96c0 builds a
 *     match named "tls" (string @0x18dee4, confirmed by read-bytes) with
 *     size 0x100, data[0]=invert, data[1..255]=glob pattern; validation
 *     strings "tls host matcher ... only for tcp" @0x18dff7/0x18e90e.
 *
 * Match data layout (net writes it, kernel matchsize contract):
 *   struct xt_tls_info { __u8 invert; char pattern[255]; };   // 256
 *   pattern is a NUL-terminated glob: '*', '?', "[...]", "[a-z]".
 *
 * Parse chain recovered from tls_mt@0x10044c: TCP header at par->thoff,
 * data offset -> TLS record, handshake type ClientHello (0x01), skip
 * session id / cipher suites / compression, walk extensions for type 0
 * (server_name), take the first server name and glob-match it.
 */
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/string.h>
#include <linux/slab.h>
#include <linux/netfilter/x_tables.h>
#include <linux/tcp.h>

struct xt_tls_info {
	__u8 invert;
	char pattern[255];
};

/* Glob matcher recovered from FUN_00100304@0x100304 (returns true=match). */
static bool tls_glob_match(const char *str, const char *pat, unsigned int depth)
{
	if (depth == 0x65)
		return false;

	for (;;) {
		unsigned char s = (unsigned char)*str;
		unsigned char p = (unsigned char)*pat;

		if (s == p) {
			if (!s)
				return true;
			pat++;
		} else if (p == '?' && s) {
			pat++;
		} else if (!s || p != '[') {
			goto star;
		} else {
			const char *q = pat + 1;
			const char *prev = pat;
			bool matched = false;

			for (;;) {
				unsigned char c = (unsigned char)*q;

				if (!c || c == ']')
					break;
				if (s == c) {
					matched = true;
					break;
				}
				if (c == '-' && *prev != '[' &&
				    (unsigned char)*prev < s &&
				    (unsigned char)q[1] > s) {
					matched = true;
					q++;
					break;
				}
				prev = q;
				q++;
			}
			if (!matched)
				return false;
			while (*q && *q != ']')
				q++;
			if (!*q)
				return false;
			pat = q + 1;
		}
		str++;
		if (!*str || !*pat)
			goto star;
	}

star:
	if (*pat == '*') {
		if (!pat[1])
			return true;
		pat++;
		for (; *str; str++)
			if (tls_glob_match(str, pat, depth + 1))
				return true;
	}
	if (!*str)
		return *pat == 0;
	return false;
}

static inline unsigned int tls_be16(const u8 *p, unsigned int i)
{
	return ((unsigned int)p[i] << 8) | p[i + 1];
}

static bool tls_mt(const struct sk_buff *skb, struct xt_action_param *par)
{
	const struct xt_tls_info *info = par->matchinfo;
	const struct tcphdr *tcph;
	const u8 *tls;
	struct sk_buff *nskb = NULL;
	unsigned int thoff = par->thoff;
	unsigned int tls_off, avail, reclen, sidlen, lc, idx2, idx3;
	unsigned int extlen_i, ext_total, off, ext_dlen;
	unsigned int name_i, namelen, n;
	char *host;
	bool invert = !!(info->invert & 1);
	bool matched = false;

	if (skb_is_nonlinear(skb)) {
		nskb = skb_copy(skb, GFP_ATOMIC);
		if (!nskb)
			return false;
		if (skb_linearize(nskb)) {
			kfree_skb(nskb);
			return false;
		}
		skb = nskb;
	}

	if (skb->len < thoff + sizeof(struct tcphdr))
		goto out;
	tcph = (const struct tcphdr *)(skb->data + thoff);
	tls_off = (const u8 *)tcph - skb->data + tcph->doff * 4;
	if (tls_off > skb->len)
		goto out;
	tls = skb->data + tls_off;
	avail = skb->len - tls_off;

	/* vendor: record must fit and be a ClientHello handshake */
	if (avail <= 0x2c)
		goto out;
	if (tls[0] != 0x16)
		goto out;
	reclen = tls_be16(tls, 3) + 5;
	if (reclen > avail)
		reclen = avail;
	reclen &= 0xffff;
	if (reclen <= 4 || tls[5] != 0x01)
		goto out;

	sidlen = tls[0x2b];
	if (sidlen + 0x2d > reclen || sidlen + 0x2e > avail)
		goto out;

	lc = tls_be16(tls, sidlen + 0x2c);
	idx2 = sidlen + 0x2b + lc;
	if (idx2 + 2 > reclen)
		goto out;
	if (idx2 + 4 > avail)
		goto out;

	/* vendor: idx3 = (idx2 + 2) + tls[idx2 + 3] (compression length) */
	idx3 = idx2 + 2 + tls[idx2 + 3];
	extlen_i = idx3 + 2;
	if (extlen_i > reclen)
		goto out;
	ext_total = tls_be16(tls, extlen_i);
	if (extlen_i + ext_total > reclen)
		goto out;

	off = 2;
	for (;;) {
		if (ext_total <= off)
			goto out;
		if (extlen_i + off + 2 > avail)
			goto out;
		if (idx3 + 4 + off + 2 > avail)
			goto out;
		ext_dlen = tls_be16(tls, idx3 + 4 + off);
		if (extlen_i + off + 4 + ext_dlen > avail)
			goto out;
		if (tls_be16(tls, extlen_i + off) == 0)
			break;
		off += 4 + ext_dlen;
	}

	if (idx3 + 9 + off + 2 > avail)
		goto out;
	namelen = tls_be16(tls, idx3 + 9 + off);
	name_i = idx3 + 0xb + off;
	n = namelen;
	if (name_i + n > avail)
		n = avail - name_i;

	host = kmalloc(n + 1, GFP_ATOMIC);
	if (!host)
		goto out;
	memcpy(host, tls + name_i, n);
	host[n] = 0;
	matched = tls_glob_match(host, info->pattern, 0);
	kfree(host);

out:
	if (nskb)
		kfree_skb(nskb);
	return invert ? !matched : matched;
}

static struct xt_match tls_mt_reg __read_mostly = {
	.name		= "tls",
	.revision	= 0,
	.family		= NFPROTO_UNSPEC,
	.match		= tls_mt,
	.matchsize	= sizeof(struct xt_tls_info),
	.me		= THIS_MODULE,
};

static int __init tls_init(void)
{
	BUILD_BUG_ON(sizeof(struct xt_tls_info) != 0x100);
	return xt_register_matches(&tls_mt_reg, 1);
}

static void __exit tls_exit(void)
{
	xt_unregister_matches(&tls_mt_reg, 1);
}

module_init(tls_init);
module_exit(tls_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("RouterOS vendor module recovered for XG-040G-MD");
MODULE_DESCRIPTION("Xtables: TLS (SNI) matching (recovered from RouterOS 7.26beta7)");
MODULE_ALIAS("ipt_tls");
