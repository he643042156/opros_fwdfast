// SPDX-License-Identifier: GPL-2.0
/*
 * merge_gate_c1.c - C1 port-mirror 46-check matrix, ported from
 * wp12c1_qemu/wp12c1_mirror.c onto the merged build.
 */
#include "merge_gate_common.h"

extern u32 mg_rd(u32 off);
extern struct switch_port *mg_port_by_id(u32 id);
int mg_c1_gate(void);

static u32 cfc_read(void) { return mg_rd(MT7531_CFC); }
static u32 pcr_read(u32 port) { return mg_rd(MT7530_PCR_P(port)); }

static bool stage(u32 a, u32 b)
{
	u32 k[4] = { a, b, a, b };

	if (!upage)
		return false;
	return !copy_to_user((void __user *)upage, k, sizeof(k));
}

static int master_mirror(u32 mirror, u32 monitor)
{
	struct ifreq ifr;

	if (!stage(mirror, monitor))
		return -ENOMEM;
	memset(&ifr, 0, sizeof(ifr));
	strscpy(ifr.ifr_name, wdev->name, IFNAMSIZ);
	ifr.ifr_data = (void __user *)upage;
	return switch_ioctl(wdev, &ifr, 0x89f5);
}

static int port_mirror(struct switch_port *port, u32 enable, u32 ingress,
		       u32 monitor)
{
	struct ifreq ifr;

	if (!stage((enable & 1) | ((ingress & 1) << 1), monitor))
		return -ENOMEM;
	memset(&ifr, 0, sizeof(ifr));
	strscpy(ifr.ifr_name, port->dev->name, IFNAMSIZ);
	ifr.ifr_data = (void __user *)upage;
	return port->dev->netdev_ops->ndo_siocdevprivate(port->dev, &ifr,
							 ifr.ifr_data, 0x89f5);
}

int mg_c1_gate(void)
{
	struct switch_type *type = wmac->type;
	struct switch_port *p2, *p4;
	u32 pmap_before;
	int ret;

	if (!type->set_mirror || !type->set_mirror_port) {
		CHECK(m4, 0, "C1 m0 slots populated: +0x158=%ps +0x160=%ps",
		      type->set_mirror, type->set_mirror_port);
		return -EINVAL;
	}
	CHECK(m4, 1, "C1 m0 slots populated: +0x158=%ps +0x160=%ps",
	      type->set_mirror, type->set_mirror_port);

	p2 = mg_port_by_id(2);
	p4 = mg_port_by_id(4);
	if (!p2 || !p4 || !p2->dev || !p4->dev) {
		CHECK(m4, 0, "C1 synthetic ports missing");
		return -EINVAL;
	}
	pr_info(TAG ": C1 ports p2=%s p4=%s\n", p2->dev->name, p4->dev->name);

	ret = master_mirror(C1_ARGS(1, 1, 2), 3u);
	CHECK(m4, ret == 0, "C1 d1 master ioctl 0x89F5 ret=%d", ret);
	CHECK(m4, (cfc_read() & MT7531_MIRROR_EN) &&
	      ((cfc_read() & MT7531_MIRROR_PORT_MASK) >> 16) == 3,
	      "C1 d1 CFC=0x%08x enable + monitor=3", cfc_read());
	CHECK(m4, pcr_read(2) & PORT_RX_MIR,
	      "C1 d1 PCR(2)=0x%08x RX_MIR set", pcr_read(2));

	ret = port_mirror(p2, 1, 0, 3);
	CHECK(m4, ret == 0, "C1 d2 port ioctl 0x89F5 ret=%d", ret);
	CHECK(m4, pcr_read(2) & PORT_TX_MIR,
	      "C1 d2 PCR(2)=0x%08x TX_MIR set", pcr_read(2));

	ret = port_mirror(p2, 0, 0, 3);
	CHECK(m4, ret == 0, "C1 d3 port ioctl delete egress ret=%d", ret);
	CHECK(m4, !(pcr_read(2) & PORT_TX_MIR),
	      "C1 d3 PCR(2)=0x%08x TX_MIR clear", pcr_read(2));

	(void)master_mirror(0u, 0xffffffffu);
	CHECK(m4, !(cfc_read() & MT7531_MIRROR_EN) &&
	      !(pcr_read(2) & (PORT_RX_MIR | PORT_TX_MIR)),
	      "C1 d4 master ioctl disable clears state (CFC=0x%08x PCR2=0x%08x)",
	      cfc_read(), pcr_read(2));

	/* r0 works on a freshly reset chip (the board reset state). */
	en7581_gsw_apply_static(gfp);
	pmap_before = cfc_read() & MT7531_CPU_PMAP_MASK;
	CHECK(m4, !(cfc_read() & MT7531_MIRROR_EN),
	      "C1 r0 static setup CFC=0x%08x CPU_PMAP=0x%02x", cfc_read(),
	      pmap_before);
	ret = type->set_mirror(wmac, 0u, 0xffffffffu);
	CHECK(m4, ret == 0 && !(cfc_read() & MT7531_MIRROR_EN),
	      "C1 r0 reset ret=%d CFC=0x%08x", ret, cfc_read());

	ret = type->set_mirror(wmac, C1_ARGS(1, 1, 2), 3u);
	CHECK(m4, ret == 0, "C1 r1 set_mirror add src2/ingress mon3 ret=%d", ret);
	CHECK(m4, (cfc_read() & MT7531_MIRROR_EN) &&
	      ((cfc_read() & MT7531_MIRROR_PORT_MASK) >> 16) == 3 &&
	      (pcr_read(2) & PORT_RX_MIR),
	      "C1 r1 CFC=0x%08x PCR(2)=0x%08x", cfc_read(), pcr_read(2));

	ret = type->set_mirror(wmac, C1_ARGS(1, 1, 2), 3u);
	CHECK(m4, ret == -EEXIST, "C1 r2 duplicate add ret=%d (want %d)", ret,
	      -EEXIST);

	ret = type->set_mirror(wmac, C1_ARGS(1, 1, 3), 2u);
	CHECK(m4, ret == -EEXIST, "C1 r3 monitor move while mirrored ret=%d", ret);

	ret = type->set_mirror(wmac, 0u, EN7581_GSW_CPU_PORT);
	CHECK(m4, ret == -EINVAL, "C1 r4 monitor=CPU6 ret=%d", ret);

	ret = type->set_mirror(wmac, 0u, 4u);
	CHECK(m4, ret == -EEXIST,
	      "C1 r5 monitor=lan4(4) while mon3 active ret=%d (want %d)", ret,
	      -EEXIST);

	ret = type->set_mirror(wmac, 0u, EN7581_GSW_NUM_PORTS);
	CHECK(m4, ret == -EINVAL, "C1 r6 monitor=%d (out of range) ret=%d",
	      EN7581_GSW_NUM_PORTS, ret);

	ret = type->set_mirror(wmac, C1_ARGS(1, 1, EN7581_GSW_CPU_PORT), 3u);
	CHECK(m4, ret == -EINVAL, "C1 r7 source=CPU6 ret=%d", ret);

	ret = type->set_mirror(wmac, C1_ARGS(1, 1, 4), 3u);
	CHECK(m4, ret == 0, "C1 r8 source=lan4(4) ingress ret=%d", ret);
	CHECK(m4, (pcr_read(4) & PORT_RX_MIR) &&
	      ((cfc_read() & MT7531_MIRROR_PORT_MASK) >> 16) == 3,
	      "C1 r8 PCR(4)=0x%08x RX_MIR set, CFC=0x%08x mon3",
	      pcr_read(4), cfc_read());

	ret = type->set_mirror_port(p4, 0, 1, 3);
	CHECK(m4, ret == 0, "C1 r8b p4 ingress del ret=%d", ret);
	CHECK(m4, !(pcr_read(4) & PORT_RX_MIR), "C1 r8b PCR(4)=0x%08x RX clear",
	      pcr_read(4));

	ret = type->set_mirror_port(p2, 1, 0, 3);
	CHECK(m4, ret == 0, "C1 r9 set_mirror_port p2 egress add ret=%d", ret);
	CHECK(m4, pcr_read(2) & PORT_TX_MIR, "C1 r9 PCR(2)=0x%08x TX_MIR set",
	      pcr_read(2));

	ret = type->set_mirror_port(p2, 1, 0, 3);
	CHECK(m4, ret == -EEXIST, "C1 r10 duplicate egress add ret=%d", ret);

	ret = type->set_mirror_port(p4, 1, 1, 3);
	CHECK(m4, ret == 0, "C1 r11 lan4 port4 add ret=%d", ret);
	CHECK(m4, pcr_read(4) & PORT_RX_MIR, "C1 r11 PCR(4)=0x%08x RX_MIR set",
	      pcr_read(4));
	ret = type->set_mirror_port(p4, 0, 1, 3);
	CHECK(m4, ret == 0, "C1 r11b lan4 port4 del ret=%d", ret);
	CHECK(m4, !(pcr_read(4) & PORT_RX_MIR), "C1 r11b PCR(4)=0x%08x RX clear",
	      pcr_read(4));

	ret = type->set_mirror_port(p2, 0, 1, 3);
	CHECK(m4, ret == 0, "C1 r12 p2 ingress del ret=%d", ret);
	CHECK(m4, !(pcr_read(2) & PORT_RX_MIR) && (pcr_read(2) & PORT_TX_MIR),
	      "C1 r12 PCR(2)=0x%08x RX clear, TX kept", pcr_read(2));

	ret = type->set_mirror_port(p2, 0, 0, 3);
	CHECK(m4, ret == 0, "C1 r13 p2 egress del ret=%d", ret);
	CHECK(m4, !(pcr_read(2) & PORT_TX_MIR), "C1 r13 PCR(2)=0x%08x TX clear",
	      pcr_read(2));
	CHECK(m4, !(cfc_read() & MT7531_MIRROR_EN),
	      "C1 r13 CFC=0x%08x disabled once no source port is left",
	      cfc_read());

	ret = type->set_mirror(wmac, 0u, 3u);
	CHECK(m4, ret == 0, "C1 r14 monitor-only program ret=%d", ret);
	CHECK(m4, (cfc_read() & MT7531_MIRROR_EN) &&
	      ((cfc_read() & MT7531_MIRROR_PORT_MASK) >> 16) == 3,
	      "C1 r14 CFC=0x%08x enable + monitor=3", cfc_read());

	ret = type->set_mirror(wmac, 0u, 0xffffffffu);
	CHECK(m4, ret == 0, "C1 r15 master disable ret=%d", ret);
	CHECK(m4, !(cfc_read() & MT7531_MIRROR_EN), "C1 r15 CFC=0x%08x disabled",
	      cfc_read());
	{
		u32 p;
		bool clean = true;

		for (p = 0; p < EN7581_GSW_NUM_PORTS; p++)
			if (pcr_read(p) & (PORT_RX_MIR | PORT_TX_MIR))
				clean = false;
		CHECK(m4, clean, "C1 r15 all PCR mirror bits clear");
	}

	CHECK(m4, !(pcr_read(EN7581_GSW_CPU_PORT) & (PORT_RX_MIR | PORT_TX_MIR)),
	      "C1 r16 PCR(CPU6)=0x%08x has no mirror bits",
	      pcr_read(EN7581_GSW_CPU_PORT));

	{
		u32 cfc = cfc_read();

		CHECK(m4, (cfc & MT7531_CPU_PMAP_MASK) == pmap_before,
		      "C1 r17 CFC=0x%08x CPU_PMAP preserved (0x%02x, was 0x%02x)",
		      cfc, cfc & MT7531_CPU_PMAP_MASK, pmap_before);
	}

	ret = type->set_mirror(wmac, 0u, 4u);
	CHECK(m4, ret == 0, "C1 r18 monitor-only lan4(4) ret=%d", ret);
	CHECK(m4, (cfc_read() & MT7531_MIRROR_EN) &&
	      ((cfc_read() & MT7531_MIRROR_PORT_MASK) >> 16) == 4,
	      "C1 r18 CFC=0x%08x enable + monitor=4", cfc_read());
	ret = type->set_mirror(wmac, 0u, 0xffffffffu);
	CHECK(m4, ret == 0 && !(cfc_read() & MT7531_MIRROR_EN),
	      "C1 r18b disable ret=%d CFC=0x%08x", ret, cfc_read());

	{
		struct switch_port *cpu_port = kzalloc(sizeof(*cpu_port),
						       GFP_KERNEL);

		if (!cpu_port) {
			CHECK(m4, 0, "C1 r19 kzalloc failed");
		} else {
			cpu_port->mac = wmac;
			cpu_port->id = EN7581_GSW_CPU_PORT;
			ret = type->set_mirror_port(cpu_port, 1, 1, 3);
			CHECK(m4, ret == -EINVAL,
			      "C1 r19 port slot CPU id 6 ret=%d", ret);
			CHECK(m4, !(pcr_read(EN7581_GSW_CPU_PORT) &
				    (PORT_RX_MIR | PORT_TX_MIR)),
			      "C1 r19 PCR(CPU6)=0x%08x untouched",
			      pcr_read(EN7581_GSW_CPU_PORT));
			kfree(cpu_port);
		}
	}

	pr_info(TAG ": C1 RESULT pass=%d fail=%d\n", m4_pass, m4_fail);
	return m4_fail ? -EINVAL : 0;
}
