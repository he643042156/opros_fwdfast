// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_abi_check.c - compile-time checks for the recovered userspace ABI.
 *
 * The 0x214-byte 0x89f7 structure and the 0x14-byte 0x89f5/0x89f6 argument
 * are consumed/produced by the unmodified official /nova/bin/mesh binary;
 * they must not drift.  Internal struct offsets are documented in mesh.h but
 * not asserted here because spinlock_t/timer_list sizes depend on the kernel
 * debug configuration.
 */
#include <linux/build_bug.h>
#include <linux/stddef.h>

#include "mesh.h"

static_assert(sizeof(struct mesh_ioc) == 0x214);
static_assert(offsetof(struct mesh_ioc, cmd) == 0x000);
static_assert(offsetof(struct mesh_ioc, ifindex) == 0x004);
static_assert(offsetof(struct mesh_ioc, data) == 0x008);
static_assert(offsetof(struct mesh_ioc, len) == 0x208);
static_assert(offsetof(struct mesh_ioc, out) == 0x20c);
static_assert(offsetof(struct mesh_ioc, outlen) == 0x210);

static_assert(sizeof(struct mesh_iface_arg) == 0x14);
static_assert(offsetof(struct mesh_iface_arg, value) == 0x10);

static_assert(sizeof(struct mesh_fdb_entry) == 0x50);
static_assert(offsetof(struct mesh_fdb_entry, mac) == 0x10);
static_assert(offsetof(struct mesh_fdb_entry, seq_last) == 0x18);
static_assert(offsetof(struct mesh_fdb_entry, seq_window) == 0x20);
static_assert(offsetof(struct mesh_fdb_entry, seq_tx) == 0x28);
static_assert(offsetof(struct mesh_fdb_entry, last_used) == 0x30);
static_assert(offsetof(struct mesh_fdb_entry, win_time) == 0x38);
static_assert(offsetof(struct mesh_fdb_entry, flags) == 0x40);
static_assert(offsetof(struct mesh_fdb_entry, age) == 0x44);
static_assert(offsetof(struct mesh_fdb_entry, port) == 0x48);

static_assert(sizeof(struct mesh_port) == 0x28);
static_assert(offsetof(struct mesh_port, cfg) == 0x10);
static_assert(offsetof(struct mesh_port, node) == 0x18);

static_assert(sizeof(struct mesh_aged_rec) == 0xc);
