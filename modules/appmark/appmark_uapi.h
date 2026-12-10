/* SPDX-License-Identifier: GPL-2.0 */
/*
 * appmark_uapi.h - userspace ABI of the RouterOS appmark module.
 *
 * Recovered from the official misc/appmark.ko (RouterOS 7.26beta7, Linux
 * 5.6.3, arm64, sha256 48d2c31266ed9e44577e5fcb34f08bfd04d350e0bd1d2ec2
 * 435de643580a8ae4).  The ioctl numbers, argument sizes and field order
 * below match the REA pseudocode of appmark_ioctl() at 0x100aa0 exactly:
 *
 *   0x7806        _IO('x', 6)                       reset statistics
 *   0x80047801    _IOR('x', 1, u32)                 rule count
 *   0x400c7802    _IOW('x', 2, 12-byte rule)        add rule
 *   0x400c7803    _IOW('x', 3, 12-byte rule)        del rule
 *   0x80047804    _IOR('x', 4, u32)                 stats row count
 *   0xc0087805    _IOWR('x', 5, 8-byte stats req)   read stats
 *   0x40147807    _IOW('x', 7, 20-byte addr)        add address
 *   0x40147808    _IOW('x', 8, 20-byte addr)        del address
 *
 * The official RouterOS userspace is 32-bit ARM, so the statistics
 * request carries a 32-bit buffer address (the kernel zero-extends it).
 */
#ifndef _APPMARK_UAPI_H
#define _APPMARK_UAPI_H

#include <linux/types.h>
#include <linux/ioctl.h>

#define APPMARK_IOC_MAGIC	'x'

/* Application rule: match conntrack destination port + L4 protocol. */
struct appmark_rule_info {
	__u32	id;	/* application id, 1..0x7ffe */
	__u32	port;	/* destination port, host byte order */
	__u32	proto;	/* IPPROTO_* */
};

/* Address rule: map an IPv4/IPv6 address to an application id. */
struct appmark_addr_info {
	__u32	id;	/* application id, 1..0x7ffe */
	__u32	addr[4];/* 16 raw address bytes; IPv4 uses addr[0] */
};

/* Statistics request.  size must be a multiple of 20 (row size). */
struct appmark_stats_req {
	__u32	buf;	/* user buffer address (32-bit compat address) */
	__u32	size;	/* buffer size in bytes */
};

/*
 * Statistics row (20 bytes, packed):
 *   u32 id;
 *   u64 bytes[2];
 *
 * bytes[0]/bytes[1] are the two conntrack direction byte counters (slow
 * path + fast path) as aggregated by the vendor accounting extension.
 */
struct appmark_stats_row {
	__u32	id;
	__u64	bytes[2];
} __attribute__((packed));

/* xt match "appmark", revision 1, matchsize 12. */
struct appmark_mtinfo {
	__u32	id;
	__u32	mask;
	__u8	invert;
};

#define APPMARK_IOC_RESET	_IO(APPMARK_IOC_MAGIC, 6)
#define APPMARK_IOC_RULE_COUNT	_IOR(APPMARK_IOC_MAGIC, 1, __u32)
#define APPMARK_IOC_RULE_ADD	_IOW(APPMARK_IOC_MAGIC, 2, \
				     struct appmark_rule_info)
#define APPMARK_IOC_RULE_DEL	_IOW(APPMARK_IOC_MAGIC, 3, \
				     struct appmark_rule_info)
#define APPMARK_IOC_ROW_COUNT	_IOR(APPMARK_IOC_MAGIC, 4, __u32)
#define APPMARK_IOC_STATS	_IOWR(APPMARK_IOC_MAGIC, 5, \
				      struct appmark_stats_req)
#define APPMARK_IOC_ADDR_ADD	_IOW(APPMARK_IOC_MAGIC, 7, \
				     struct appmark_addr_info)
#define APPMARK_IOC_ADDR_DEL	_IOW(APPMARK_IOC_MAGIC, 8, \
				     struct appmark_addr_info)

#define APPMARK_ID_UNKNOWN	0x7fffu
#define APPMARK_ID_MASK		0x7fffu
#define APPMARK_ROW_SIZE	20
#define APPMARK_XT_REVISION	1

#endif /* _APPMARK_UAPI_H */
