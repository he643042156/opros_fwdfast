// SPDX-License-Identifier: GPL-2.0
/*
 * mesh_fdb.c - mesh forwarding database and aging.
 *
 * Recovered from RouterOS 7.26beta7 mesh.ko (sha256 5dea8195...).
 * REA addresses:
 *   FUN_00100368  mesh_fdb_hash
 *   m_fdb_init         0x1003fc
 *   m_fdb_cleanup      0x100424
 *   m_fdb_lookup       0x10049c
 *   m_fdb_delete       0x1004ec
 *   m_fdb_add          0x100534
 *   m_fdb_delete_byport 0x100630
 *   m_fdb_age          0x100698
 *   mesh_fdbage        0x101ab8
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/time.h>
#include <linux/string.h>

#include "mesh.h"

/*
 * Vendor hash of the 6-byte MAC (FUN_00100368).  The arithmetic is a
 * 32-bit mix with the 0xdeadbef5 seed; transcribed operation by operation
 * from the pseudocode, unsigned wrap-around included.
 */
static u32 mesh_fdb_hash(const u8 *p)
{
	u32 u1, u2, u3;

	u1 = p[4] + 0xdeadbef5 + (u32)p[5] * 0x100;
	u2 = (u1 ^ 0xdeadbef5) - (u1 >> 0x12 | u1 * 0x4000);
	u3 = (p[0] + 0xdeadbef5 + (u32)p[1] * 0x100 +
	      (u32)p[2] * 0x10000 + (u32)p[3] * 0x1000000 ^ u2) -
	     (u2 >> 0x15 | u2 * 0x800);
	u1 = (u1 ^ u3) - (u3 >> 7 | u3 * 0x2000000);
	u2 = (u2 ^ u1) - (u1 >> 0x10 | u1 * 0x10000);
	u3 = (u3 ^ u2) - (u2 >> 0x1c | u2 * 0x10);
	u1 = (u1 ^ u3) - (u3 >> 0x12 | u3 * 0x4000);
	return (u2 ^ u1) - (u1 >> 8 | u1 * 0x1000000);
}

int m_fdb_init(struct mesh_fdb *fdb)
{
	memset(fdb, 0, 0x800);
	fdb->root = NULL;
	fdb->count = 0;
	return 0;
}

void m_fdb_cleanup(struct mesh_fdb *fdb)
{
	int i;

	for (i = 0; i < 256; i++) {
		struct mesh_fdb_entry *e;

		while ((e = fdb->bucket[i]) != NULL) {
			fdb->bucket[i] = e->next;
			if (e->next)
				e->next->pprev = &fdb->bucket[i];
			fdb->count--;
			kfree(e);
		}
	}
	fdb->root = NULL;
}

struct mesh_fdb_entry *m_fdb_lookup(struct mesh_fdb *fdb, const void *mac)
{
	u32 h = mesh_fdb_hash(mac) & 0xff;
	struct mesh_fdb_entry *e = fdb->bucket[h];

	while (e && memcmp(mac, e->mac, 6) != 0)
		e = e->next;
	return e;
}

void m_fdb_delete(struct mesh_fdb *fdb, struct mesh_fdb_entry *e)
{
	*e->pprev = e->next;
	if (e->next)
		e->next->pprev = e->pprev;
	fdb->count--;
	if (fdb->root == e)
		fdb->root = NULL;
	kfree(e);
}

/*
 * m_fdb_add - insert/refresh an entry.
 * Vendor allocation: kmem_cache_alloc(kmalloc_caches[...], GFP_ATOMIC) then
 * memset(0x50); using kmalloc(sizeof(*e), GFP_ATOMIC) selects the same
 * kmalloc cache, so the allocation behaviour is unchanged.
 */
struct mesh_fdb_entry *m_fdb_add(struct mesh_fdb *fdb, const void *mac,
				 const u32 *cfg, struct mesh_port *port)
{
	struct mesh_fdb_entry *e;
	u32 h;

	e = kmalloc(sizeof(*e), GFP_ATOMIC);
	if (!e)
		return NULL;

	memset(e, 0, 0x50);
	memcpy(e->mac, mac, 6);
	e->last_used = jiffies;
	e->flags = cfg[0];
	e->age = clock_t_to_jiffies(cfg[1]);
	e->port = port;
	/* Vendor used prandom_u32(); 6.18 removed the non-state helper. */
	e->seq_tx = get_random_u32();
	e->win_time = jiffies - 3000;
	if (e->flags & MESH_FDB_ROOT)
		fdb->root = e;

	h = mesh_fdb_hash(mac) & 0xff;
	e->next = fdb->bucket[h];
	if (e->next)
		e->next->pprev = &e->next;
	fdb->bucket[h] = e;
	e->pprev = &fdb->bucket[h];
	fdb->count++;
	return e;
}

int m_fdb_delete_byport(struct mesh_fdb *fdb, struct mesh_port *port)
{
	int i, count = 0;

	for (i = 0; i < 256; i++) {
		struct mesh_fdb_entry *e = fdb->bucket[i];

		while (e) {
			struct mesh_fdb_entry *next = e->next;

			if (e->port == port) {
				count++;
				m_fdb_delete(fdb, e);
			}
			e = next;
		}
	}
	return count;
}

/*
 * m_fdb_age - walk the whole FDB and report expired entries to userspace.
 * Expiry test: (s64)((last_used - jiffies) + age) < 0.  Aged records are
 * packed into one netlink message (m_notify_aged_*), group 1.
 */
void m_fdb_age(struct mesh_fdb *fdb, struct mesh_priv *priv)
{
	struct sk_buff *msg = NULL;
	int i;

	for (i = 0; i < 256; i++) {
		struct mesh_fdb_entry *e;

		for (e = fdb->bucket[i]; e; e = e->next) {
			if (e->age != 0 &&
			    (s64)((e->last_used - jiffies) + e->age) < 0) {
				if (!msg) {
					msg = m_notify_aged_alloc(priv);
					if (!msg)
						return;
				}
				if (m_notify_aged_add(msg, e) < 1) {
					m_notify_aged_send(msg);
					msg = NULL;
				}
			}
		}
	}
	if (msg)
		m_notify_aged_send(msg);
}

void mesh_fdbage(struct timer_list *t)
{
	struct mesh_priv *priv = container_of(t, struct mesh_priv,
					      fdbage_timer);

	m_fdb_age(&priv->fdb, priv);
	mod_timer(t, jiffies + 100);
}
