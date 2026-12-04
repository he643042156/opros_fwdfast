// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_core.c - shared RAM GSW window, synthetic fp, ATU model.
 * Same construction the per-wave scaffolds used: a 0x8000 RAM window, an
 * ATC command model thread (needs -smp 2), the synthetic fp published
 * through the C4 kprobe-resolved setter.
 */
#include "merge_gate_common.h"

struct net_device *wdev, *wnot;
struct switch_mac *wmac;
struct switch_type ltype;
struct en7581_fp *gfp;
struct platform_device *gpdev;
u8 *fake_buf;
unsigned long upage;
struct task_struct *atu_thread;
bool atu_stop;
spinlock_t model_lock;
int mg_pass, mg_fail;
int m1_pass, m1_fail, m3_pass, m3_fail, m4_pass, m4_fail,
    m5_pass, m5_fail, m6_pass, m6_fail, m7_pass, m7_fail;

static struct {
	bool valid;
	u16 vid;
	u8 mac[ETH_ALEN];
	u8 mask;
	u8 type;
	u8 aging;
} atu[EN7581_GSW_NUM_FDB_RECORDS];	/* C5: full table size */

/* switch_port_ioctl / switch_mdb_destroy are not exported by the frozen
 * core; resolve them by kprobe like the other text symbols. */
unsigned long mg_kprobe_addr(const char *name)
{
	struct kprobe kp = { .symbol_name = name };
	unsigned long addr = 0;

	if (register_kprobe(&kp) == 0) {
		addr = (unsigned long)kp.addr;
		unregister_kprobe(&kp);
	}
	return addr;
}

static inline u32 mrd(u32 off)
{
	return *(u32 *)(fake_buf + (off & (WIN_BYTES - 1)));
}

static inline void mwr(u32 off, u32 val)
{
	*(u32 *)(fake_buf + (off & (WIN_BYTES - 1))) = val;
}

u32 mg_rd(u32 off) { return mrd(off); }
void mg_wr(u32 off, u32 val) { mwr(off, val); }

static int atu_find(u16 vid, const u8 *mac)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(atu); i++)
		if (atu[i].valid && atu[i].vid == vid &&
		    !memcmp(atu[i].mac, mac, ETH_ALEN))
			return i;
	return -1;
}

int mg_atu_find(u16 vid, const u8 *mac)
{
	return atu_find(vid, mac);
}

u8 mg_atu_mask(int idx)
{
	return idx >= 0 ? atu[idx].mask : 0;
}

void mg_atu_clear(int idx)
{
	if (idx >= 0)
		atu[idx].valid = false;
}

static void atu_parse(u16 *vid, u8 mac[ETH_ALEN], u8 *mask, u8 *type,
		      u8 *aging)
{
	u32 r0 = mrd(ATA1_OFF), r1 = mrd(ATA2_OFF), r2 = mrd(ATWD_OFF);

	mac[0] = (r0 >> 24) & 0xff;
	mac[1] = (r0 >> 16) & 0xff;
	mac[2] = (r0 >> 8) & 0xff;
	mac[3] = r0 & 0xff;
	mac[4] = (r1 >> 24) & 0xff;
	mac[5] = (r1 >> 16) & 0xff;
	*vid = r1 & 0xfff;
	*mask = (r2 >> PORT_MAP_SHIFT) & 0xff;
	*type = (r2 >> ENT_STATUS_SHIFT) & 0x3;
	*aging = (r2 >> AGE_TIMER_SHIFT) & 0xff;
}

static void atu_stage(u16 vid, u8 mask, const u8 *mac, u8 type, u8 aging,
		      u32 *r0, u32 *r1, u32 *r2)
{
	*r0 = ((u32)mac[0] << 24) | ((u32)mac[1] << 16) |
	      ((u32)mac[2] << 8) | mac[3];
	*r1 = ((u32)mac[4] << 24) | ((u32)mac[5] << 16) | (vid & 0xfff);
	*r2 = ((u32)type << ENT_STATUS_SHIFT) |
	      ((u32)mask << PORT_MAP_SHIFT) |
	      ((u32)aging << AGE_TIMER_SHIFT);
}

static u32 atu_search(u32 cmd);

static u32 atu_cmd(u32 cmd)
{
	u16 vid;
	u8 mac[ETH_ALEN], mask, type, aging;
	u32 r0, r1, r2, atc = 0;
	int i;

	if (cmd == 2) {
		memset(atu, 0, sizeof(atu));
		return atc;
	}
	if (cmd == 4 || cmd == 5)	/* START / NEXT search */
		return atu_search(cmd);
	atu_parse(&vid, mac, &mask, &type, &aging);
	if (cmd == 1) {		/* FDB_WRITE */
		if (type == 0) {
			i = atu_find(vid, mac);
			if (i >= 0)
				atu[i].valid = false;
			return atc;
		}
		i = atu_find(vid, mac);
		if (i < 0) {
			for (i = 0; i < ARRAY_SIZE(atu); i++)
				if (!atu[i].valid)
					break;
			if (i == ARRAY_SIZE(atu))
				return ATC_INVALID_BIT;
		}
		atu[i].valid = true;
		atu[i].vid = vid;
		memcpy(atu[i].mac, mac, ETH_ALEN);
		atu[i].mask = mask;
		atu[i].type = type;
		atu[i].aging = aging;
		return atc;
	}
	if (cmd == 0) {		/* FDB_READ */
		i = atu_find(vid, mac);
		if (i < 0) {
			atc |= ATC_INVALID_BIT;
			return atc;
		}
		atu_stage(atu[i].vid, atu[i].mask, atu[i].mac, atu[i].type,
			  atu[i].aging, &r0, &r1, &r2);
		/* The read-back lands in the result registers TSRA1/TSRA2/
		 * ATRD (0x84/0x88/0x8c), not the staging registers. */
		mwr(TSRA1_OFF, r0);
		mwr(TSRA2_OFF, r1);
		mwr(ATRD_OFF, r2);
		return atc;
	}
	return ATC_INVALID_BIT;
}


/* ----------------------------------------------------- [C5] search model */
/*
 * The C4 scaffold modelled FDB_READ/WRITE/FLUSH only.  C5 needs the ATU
 * linear search the dump walk uses: AC_CMD=4 (START) restarts the scan at
 * index 0 and AC_CMD=5 (NEXT) continues after the last hit.  SRCH_HIT is
 * set when the scan landed on a valid entry (TSRA1/TSRA2/ATRD then hold
 * its fields) and SRCH_END when no further valid entry exists; both bits
 * can be set on the final hit, exactly like the MT7531 ATC register.
 * Search mode 1 suppresses both bits so the gate can prove the backend's
 * iteration bound bails out instead of spinning.
 */
#define ATC_SRCH_HIT_BIT	BIT(13)
#define ATC_SRCH_END_BIT	BIT(14)

static u32 atu_search_cursor;	/* index of the last reported hit */
static int atu_search_starts;
static int atu_search_mode;

void mg_atu_set_search_mode(int mode)
{
	atu_search_mode = mode;
}

int mg_atu_search_starts(void)
{
	return atu_search_starts;
}

void mg_atu_flush(void)
{
	memset(atu, 0, sizeof(atu));
	atu_search_cursor = 0;
}

int mg_atu_count(void)
{
	int i, n = 0;

	for (i = 0; i < ARRAY_SIZE(atu); i++)
		if (atu[i].valid)
			n++;
	return n;
}

/* Direct model insert (C4 already proved the register write path). */
int mg_atu_seed(u16 vid, const u8 *mac, u8 mask, u8 type, u8 aging)
{
	int i = atu_find(vid, mac);

	if (i < 0) {
		for (i = 0; i < ARRAY_SIZE(atu); i++)
			if (!atu[i].valid)
				break;
		if (i == ARRAY_SIZE(atu))
			return -ENOSPC;
	}
	atu[i].valid = true;
	atu[i].vid = vid;
	memcpy(atu[i].mac, mac, ETH_ALEN);
	atu[i].mask = mask;
	atu[i].type = type;
	atu[i].aging = aging;
	return i;
}

static bool atu_valid_after(u32 idx)
{
	u32 i;

	for (i = idx + 1; i < ARRAY_SIZE(atu); i++)
		if (atu[i].valid)
			return true;
	return false;
}

/* START (4) / NEXT (5); returns the ATC readback (HIT/END bits). */
static u32 atu_search(u32 cmd)
{
	u32 i, from = (cmd == 4) ? 0 : atu_search_cursor + 1;

	if (cmd == 4)
		atu_search_starts++;

	if (atu_search_mode == 1)
		return 0;	/* suppress HIT and END: the walk must time out */

	for (i = from; i < ARRAY_SIZE(atu); i++) {
		u32 r0, r1, r2;

		if (!atu[i].valid)
			continue;
		atu_search_cursor = i;
		atu_stage(atu[i].vid, atu[i].mask, atu[i].mac, atu[i].type,
			  atu[i].aging, &r0, &r1, &r2);
		mwr(TSRA1_OFF, r0);
		mwr(TSRA2_OFF, r1);
		mwr(ATRD_OFF, r2);
		return ATC_SRCH_HIT_BIT |
		       (atu_valid_after(i) ? 0 : ATC_SRCH_END_BIT);
	}

	return ATC_SRCH_END_BIT;
}

/*
 * The backend polls ATC (0x80) through its own readl(), so the model cannot
 * be driven from the gate's accessor; a kthread services the handshake like
 * the silicon does.  The thread is started only after the window exists and
 * is always stopped before the window is freed (both the success and the
 * error paths), so it can never execute freed module text.
 */
static int atu_model_thread(void *arg);

static int atu_model_thread(void *arg)
{
	(void)arg;
	while (!kthread_should_stop() && !READ_ONCE(atu_stop)) {
		u32 atc;

		if (!fake_buf) {
			cond_resched();
			continue;
		}
		atc = mrd(ATC_OFF);
		if (atc & ATC_BUSY_BIT) {
			u32 res;

			spin_lock(&model_lock);
			res = atu_cmd(atc & ~ATC_BUSY_BIT);
			spin_unlock(&model_lock);
			mwr(ATC_OFF, (atc & ~ATC_BUSY_BIT) | res);
		}
		cond_resched();
	}
	return 0;
}

static int mg_ndo_init(struct net_device *dev)
{
	return 0;
}

static const struct net_device_ops mg_ndo = {
	.ndo_init = mg_ndo_init,
};

static int mg_master_ndo_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	(void)dev;
	dev_kfree_skb(skb);
	return NETDEV_TX_OK;
}

const struct net_device_ops mg_master_ndo = {
	.ndo_init		= mg_ndo_init,
	.ndo_start_xmit		= mg_master_ndo_start_xmit,
};

int mg_win_setup(void)
{
	gpdev = platform_device_alloc("mergeqemu", -1);
	if (!gpdev)
		return -ENOMEM;
	if (platform_device_add(gpdev))
		return -ENODEV;
	gfp = kzalloc(sizeof(*gfp), GFP_KERNEL);
	if (!gfp)
		return -ENOMEM;
	mutex_init(&gfp->lock);
	spin_lock_init(&gfp->gsw_lock);
	spin_lock_init(&gfp->mdio_lock);
	gfp->dev = &gpdev->dev;
	fake_buf = vzalloc(WIN_BYTES);
	if (!fake_buf)
		return -ENOMEM;
	gfp->sw.base = (void __iomem *)fake_buf;
	gfp->sw.size = WIN_BYTES;
	gfp->sw.present = true;
	spin_lock_init(&model_lock);
	atu_thread = kthread_run(atu_model_thread, NULL, "mg_atu");
	if (IS_ERR(atu_thread))
		return PTR_ERR(atu_thread);
	upage = vm_mmap(NULL, 0, PAGE_SIZE, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, 0);
	if (IS_ERR_VALUE(upage))
		return (int)upage;
	return 0;
}

struct switch_port *mg_port_by_id(u32 id)
{
	return wmac->ports_by_id[id];
}

struct switch_port *mg_first_port(void)
{
	u32 i;

	for (i = 0; i < wmac->port_count && i < 128; i++)
		if (wmac->ports[i] && wmac->ports[i]->dev)
			return wmac->ports[i];
	return NULL;
}

int mg_win_teardown(void)
{
	if (atu_thread) {
		WRITE_ONCE(atu_stop, true);
		kthread_stop(atu_thread);
		atu_thread = NULL;
	}
	en7581_gsw_qemu_set_fp(NULL);
	kfree(gfp);
	gfp = NULL;
	if (fake_buf) {
		vfree(fake_buf);
		fake_buf = NULL;
	}
	if (upage) {
		vm_munmap(upage, PAGE_SIZE);
		upage = 0;
	}
	if (gpdev) {
		platform_device_unregister(gpdev);
		gpdev = NULL;
	}
	return 0;
}
