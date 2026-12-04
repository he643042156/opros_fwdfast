// SPDX-License-Identifier: GPL-2.0
/*
 * gre.c - GRE protocol registry and peer handles.
 *
 * Reconstructed from packet_hook.ko:
 *	gre_peer_handle_get          0x109804
 *	gre_peer_handle_put          0x109770
 *	gre_peer_handle_rcu_free     0x1097e8
 *	register_gre_proto           0x109b88
 *	unregister_gre_proto         0x109b08
 *	register_gre6_proto          0x109be0
 *	unregister_gre6_proto        0x109b48
 *	register_proto               0x109c30
 *	unregister_proto             0x109c70
 *
 * Peer handles are reference counted and carry a per-CPU id allocated from
 * per_cpu_id_start; l2tp uses them to key its tunnel state on the inner
 * GRE session id.
 */
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/hashtable.h>
#include <linux/percpu.h>
#include <linux/rcupdate.h>
#include "packet_hook.h"

#define GRE_PEER_HASH_BITS	7
#define GRE_PROTO_BUCKETS	16

struct fp_gre_peer {
	struct hlist_node hash;	/* vendor +0x00 */
	struct rcu_head rcu;	/* vendor +0x10 */
	u32 key1;		/* vendor +0x20 */
	u32 key2;		/* vendor +0x24 */
	int refcnt;		/* vendor +0x28 */
	u32 __percpu *ids;	/* vendor +0x30 */
};

static DEFINE_MUTEX(gre_peer_lock);
static DECLARE_HASHTABLE(gre_peers, GRE_PEER_HASH_BITS);

static DEFINE_MUTEX(gre_proto_lock);
static LIST_HEAD(gre_proto_v4[GRE_PROTO_BUCKETS]);
static LIST_HEAD(gre_proto_v6[GRE_PROTO_BUCKETS]);

static void fp_gre_peer_free(struct rcu_head *rcu)
{
	struct fp_gre_peer *p = container_of(rcu, struct fp_gre_peer, rcu);

	free_percpu(p->ids);
	kfree(p);
}

struct fp_gre_peer *gre_peer_handle_get(u32 key1, u32 key2)
{
	struct fp_gre_peer *p;
	u32 bucket = (key1 ^ key2) & (HASH_SIZE(gre_peers) - 1);

	mutex_lock(&gre_peer_lock);
	hash_for_each_possible(gre_peers, p, hash, bucket) {
		if (p->key1 == key1 && p->key2 == key2) {
			p->refcnt++;
			mutex_unlock(&gre_peer_lock);
			return p;
		}
	}

	p = kzalloc(sizeof(*p), GFP_KERNEL);
	if (!p)
		goto out;
	p->key1 = key1;
	p->key2 = key2;
	p->refcnt = 1;
	p->ids = alloc_percpu(u32);
	if (!p->ids) {
		kfree(p);
		p = NULL;
		goto out;
	}
	{
		int cpu;

		for_each_online_cpu(cpu)
			*per_cpu_ptr(p->ids, cpu) = *per_cpu_ptr(&per_cpu_id_start,
								  cpu);
	}
	hash_add(gre_peers, &p->hash, bucket);
out:
	mutex_unlock(&gre_peer_lock);
	return p;
}
EXPORT_SYMBOL_GPL(gre_peer_handle_get);

void gre_peer_handle_put(struct fp_gre_peer *p)
{
	if (!p)
		return;
	mutex_lock(&gre_peer_lock);
	if (--p->refcnt == 0) {
		hash_del(&p->hash);
		call_rcu(&p->rcu, fp_gre_peer_free);
	}
	mutex_unlock(&gre_peer_lock);
}
EXPORT_SYMBOL_GPL(gre_peer_handle_put);

static int fp_gre_proto_register(struct list_head *buckets,
				 struct fp_gre_proto *p)
{
	if (!p)
		return -EINVAL;
	mutex_lock(&gre_proto_lock);
	list_add_tail(&p->list, &buckets[p->type & 0xf]);
	mutex_unlock(&gre_proto_lock);
	return 0;
}

static void fp_gre_proto_unregister(struct fp_gre_proto *p)
{
	if (!p)
		return;
	mutex_lock(&gre_proto_lock);
	list_del_init(&p->list);
	mutex_unlock(&gre_proto_lock);
	synchronize_net();
}

int register_gre_proto(struct fp_gre_proto *p)
{
	return fp_gre_proto_register(gre_proto_v4, p);
}
EXPORT_SYMBOL_GPL(register_gre_proto);

void unregister_gre_proto(struct fp_gre_proto *p)
{
	fp_gre_proto_unregister(p);
}
EXPORT_SYMBOL_GPL(unregister_gre_proto);

int register_gre6_proto(struct fp_gre_proto *p)
{
	return fp_gre_proto_register(gre_proto_v6, p);
}
EXPORT_SYMBOL_GPL(register_gre6_proto);

void unregister_gre6_proto(struct fp_gre_proto *p)
{
	fp_gre_proto_unregister(p);
}
EXPORT_SYMBOL_GPL(unregister_gre6_proto);
