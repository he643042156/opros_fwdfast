// SPDX-License-Identifier: GPL-2.0
/*
 * ftp.c - FTP control-channel helper.
 *
 * Reconstructed from RouterOS 7.26beta7 unicl.ko (Linux 5.6.3):
 *	ftp_parse_ipv4		0x103c08	(FUN_00103c08)
 *	try_rfc959		0x103ca8
 *	try_eprt		0x103cb4
 *	translate_ftp		0x103d24
 *	change_tcp_packet	0x105068
 *	add_module		0x103f40
 *	remove_module		0x103fb0
 *
 * Command match table recovered from .rodata+0x10 of the vendor
 * binary: {mask 1, "PORT", ' ', 0x0d}, {mask 2, "227 ", '(', ')'},
 * {mask 1, "EPRT", ' ', 0x0d}; mask bit0 = dport match, bit1 = sport
 * match (both computed in process_ippacket before the call).
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/ip.h>
#include <linux/tcp.h>
#include <net/checksum.h>
#include "unicl.h"

struct unicl_ftp_module ftp_module = {
	.ports		= { 0 },
	.translate	= translate_ftp,
	.list		= LIST_HEAD_INIT(ftp_module.list),
};

LIST_HEAD(unicl_module_list);			/* .data+0x358 (0x105870) */

typedef int (*ftp_parse_fn)(const char *buf, u32 len, __be32 *out,
			    char arg, u32 *cursor);

int add_module(struct unicl_ftp_module *mod)			/* 0x103f40 */
{
	struct unicl_ftp_module *m;

	list_for_each_entry(m, &unicl_module_list, list)
		if (m == mod) {
			printk("add_module failed: module already added\n");
			return -EEXIST;
		}
	list_add_tail(&mod->list, &unicl_module_list);
	return 0;
}

int remove_module(struct unicl_ftp_module *mod)		/* 0x103fb0 */
{
	struct unicl_ftp_module *m;

	list_for_each_entry(m, &unicl_module_list, list)
		if (m == mod) {
			list_del_init(&mod->list);
			return 0;
		}
	printk("remove_module failed: module is not added\n");
	return -ENOENT;
}

/*
 * ftp_parse_ipv4 - four separator-delimited decimals into a network
 * order address (FUN_00103c08).  Returns the consumed length (the
 * position of the character that terminated the 4th group) so the
 * caller knows how many payload bytes to replace, 0 on mismatch and
 * -1 when the buffer ends first.
 */
static int ftp_parse_ipv4(const char *buf, u32 len, __be32 *out,
			  char sep, char end)			/* 0x103c08 */
{
	u32 val = 0, idx = 0, addr = 0;
	int groups = 0;
	char c;

	*out = 0;
	for (;;) {
		if (idx >= len)
			return -1;
		c = buf[idx] - '0';
		if ((u8)c < 10) {
			val = (u8)c + val * 10;
		} else {
			c = buf[idx];
			groups++;
			addr = (addr >> 8) | val << 24;
			if (groups == 4) {
				if (c == end || c == sep) {
					*out = (__force __be32)addr;
					return idx;
				}
				return 0;
			}
			if (c != sep)
				return 0;
			val = 0;
		}
		idx++;
	}
}

/* try_rfc959 - "h1,h2,h3,h4[,...]" (PORT / 227) (0x103ca8). */
static int try_rfc959(const char *buf, u32 len, __be32 *out,
		      char end, u32 *cursor)			/* 0x103ca8 */
{
	return ftp_parse_ipv4(buf, len, out, ',', end);
}

/*
 * try_eprt - "EPRT |1|a.b.c.d|port|" (0x103cb4).  The delimiter is
 * the first byte; it must not be a digit, buf[1] must be '1' (IPv4)
 * and buf[2] must repeat the delimiter.  The cursor moves past the
 * "|1|" prefix and the address is parsed with '.' separators
 * terminated by the delimiter.
 */
static int try_eprt(const char *buf, u32 len, __be32 *out,
		    char arg, u32 *cursor)			/* 0x103cb4 */
{
	char delim;

	if (len < 4)
		return -1;
	delim = buf[0];
	if ((u8)(delim - '0') < 10)
		return 0;
	if ((u8)(delim - '!') > '~' - '!')
		return 0;
	if (buf[1] != '1' || buf[2] != buf[0])
		return 0;
	*cursor += 3;
	return ftp_parse_ipv4(buf + 3, len - 3, out, '.', buf[2]);
}

static const struct ftp_cmd {
	u32		mask;		/* bit0 dport, bit1 sport */
	const char	*cmd;		/* 4-character prefix */
	u32		min_len;	/* vendor field at +0x10, always 4 */
	u8		sep;		/* separator scanned after the prefix */
	u8		arg;		/* parser end character */
	ftp_parse_fn	parse;
} ftp_cmds[3] = {
	{ 1, "PORT", 4, ' ', 0x0d, try_rfc959 },
	{ 2, "227 ", 4, '(', ')',   try_rfc959 },
	{ 1, "EPRT", 4, ' ', 0x0d, try_eprt },
};

static const char *const ftp_names[3] = { "PORT", "227 ", "EPRT" };

/*
 * translate_ftp - rewrite the address inside a client's PORT/EPRT
 * command (or the "227" reply of an ftpd behind the hotspot NAT) to
 * the NAT address the packet already carries (0x103d24).  Only runs
 * at PRE_ROUTING (dir 0); dir 1 is skipped exactly like the vendor.
 */
int translate_ftp(struct sk_buff *skb, struct unicl_ct *ct,
		   struct unicl_rule *rule, u32 dir, u32 mask)	/* 0x103d24 */
{
	struct iphdr *iph = (struct iphdr *)skb_network_header(skb);
	struct tcphdr *th;
	u8 *payload;
	u32 plen, i, off, cursor;
	__be32 parsed, new_ip;
	char newbuf[16];
	int ret;

	th = (struct tcphdr *)((u8 *)iph + iph->ihl * 4);
	payload = (u8 *)th + th->doff * 4;
	plen = skb->len - (payload - (u8 *)iph);
	if (!plen || dir == 1)
		return 1;

	new_ip = iph->saddr;

	for (i = 0; i < 3; i++) {
		const struct ftp_cmd *cmd = &ftp_cmds[i];

		if (!(mask & cmd->mask))
			continue;
		if (plen < 5) {
			if (!strncasecmp(payload, cmd->cmd, plen))
				goto partial;
			continue;
		}
		if (strncasecmp(payload, cmd->cmd, 4))
			continue;

		for (off = 4; payload[off] != cmd->sep; off++) {
			if (plen - 1 == off)
				goto partial;
		}

		cursor = off + 1;
		parsed = 0;
		ret = cmd->parse(payload + cursor, plen - cursor, &parsed,
				 cmd->arg, &cursor);
		if (ret > 0) {
			if (parsed != rule->cfg.addr)
				return 1;
			if (cmd->parse == try_rfc959)
				sprintf(newbuf, "%u,%u,%u,%u",
					ntohl(new_ip) >> 24 & 0xff,
					ntohl(new_ip) >> 16 & 0xff,
					ntohl(new_ip) >> 8 & 0xff,
					ntohl(new_ip) & 0xff);
			else
				sprintf(newbuf, "%pI4", &new_ip);
			return change_tcp_packet(skb, ct, dir, cursor, ret,
						 newbuf, strlen(newbuf));
		}
		if (ret != 0)
			goto partial;
	}
	return 1;

partial:
	if (net_ratelimit())
		printk("translate_ftp: partial %s %u+%u\n",
		       ftp_names[i], ntohl(iph->daddr), plen);
	return 0;
}

/*
 * change_tcp_packet - replace old_len bytes at offset inside the TCP
 * payload with new_len bytes, resizing the skb and fixing the
 * sequence-delta tracker, IP and TCP checksums (0x105068).
 */
int change_tcp_packet(struct sk_buff *skb, struct unicl_ct *ct,
		      u32 dir, u32 offset, u32 old_len,
		      const void *new_buf, u32 new_len)		/* 0x105068 */
{
	struct iphdr *iph = (struct iphdr *)skb_network_header(skb);
	struct tcphdr *th = (struct tcphdr *)((u8 *)iph + iph->ihl * 4);
	struct unicl_ct_seqadj *adj = &ct->seqadj[dir];
	u32 newlen = skb->len + (new_len - old_len);
	u8 *payload = (u8 *)th + th->doff * 4;
	u32 ihl = iph->ihl * 4, doff = th->doff * 4;
	s32 delta = new_len - old_len;
	u32 seq, sum;
	int i;

	if (newlen >= 0x10000) {
		if (!net_ratelimit())
			return 0;
		printk("change_tcp_packet: nat'ed packet exceeds maximum "
		       "packet size\n");
		return 0;
	}

	if (newlen != skb->len) {
		int tailroom = 0;

		if (!skb_is_nonlinear(skb))
			tailroom = skb_tailroom(skb);
		if ((u32)(skb->len + tailroom) < newlen &&
		    pskb_expand_head(skb, 0,
				     (new_len - old_len) - tailroom,
				     GFP_ATOMIC)) {
			printk("resize_packet failed!!\n");
			return 0;
		}
		iph = (struct iphdr *)skb_network_header(skb);
		th = (struct tcphdr *)((u8 *)iph + iph->ihl * 4);
		payload = (u8 *)th + th->doff * 4;
	}

	/* remember how much this direction's sequence space moved */
	seq = ntohl(th->seq);
	if (adj->delta == delta || (s32)(adj->last_seq - seq) < 0) {
		adj->last_seq = seq;
		adj->delta = delta;
		adj->delta2 = newlen + delta - skb->len;
	}

	/* move the tail, insert the new bytes, resize */
	memmove(payload + offset + new_len, payload + offset + old_len,
		skb_tail_pointer(skb) - (payload + offset + old_len));
	memcpy(payload + offset, new_buf, new_len);
	if (skb->len < newlen)
		skb_put(skb, newlen - skb->len);
	else
		skb_trim(skb, newlen);

	iph->tot_len = htons(newlen);

	/* TCP checksum over the whole segment */
	th->check = 0;
	sum = csum_partial(payload, newlen - ihl - doff, 0);
	sum = csum_partial(th, doff, sum);
	sum = csum_tcpudp_nofold(iph->saddr, iph->daddr,
				 newlen - ihl, IPPROTO_TCP, sum);
	th->check = csum_fold(sum);

	/* IP header checksum */
	iph->check = 0;
	sum = *(u32 *)iph + *(u32 *)((u8 *)iph + 4) +
	      *(u32 *)((u8 *)iph + 8) + *(u32 *)((u8 *)iph + 12);
	for (i = 4; i < iph->ihl; i++)
		sum += ((u32 *)iph)[i];
	iph->check = csum_fold(sum);

	return 1;
}
