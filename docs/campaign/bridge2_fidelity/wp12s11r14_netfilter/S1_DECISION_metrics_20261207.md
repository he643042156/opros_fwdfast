# S-1 裁定记录：bridge2 fake-rtable metrics 对齐（不应用）

- 日期：2026-12-07
- 波次：W4-B2
- 对象：冻结模块 `$R/bridge2` 的 `br_nf_core.c` / fake_rtable metrics
- 裁定：**不改（documented-not-needed）**；不产生 S-1 豁免条目，因为未发生变更
- 生产身份：#147 未动；#149 scratch 未重建

## 1. 背景

W2-D3 矩阵 R11 把 fake-rtable metrics 记为 PARTIAL，理由是「6.18 的 `br->metrics` 随桥 MTU 更新，而官方 5.6.3 的 `br_dst_default_metrics` 固定 1500」。本波按 R-01 先用 REA 在官方二进制上做函数级确认，再决定是否打对齐补丁。

## 2. REA 证据（官方侧）

- 官方 `bridge2.ko`（`work/rootfs/lib/modules/5.6.3/net/bridge/bridge2.ko`，sha256 `e492c37e…`）
  - `br_netfilter_rtable_init @ 0x10f64c`：metrics 指针 = `0x128550 | 1`（read-only），ops = `0x129a40`。
  - 字面量池 `0x10f680 = 0x128550`、`0x10f688 = 0x129a40`。
  - metrics 数组 `0x128550`：`[0]=0`、`[1]=1500`（`RTAX_MTU-1`），其余 0。
  - `fake_dst_ops @ 0x129a40`：`mtu` 指针（+0x20）= `0x10f640`；`fake_mtu` 指令 `ldr x0,[x0]; ldr w0,[x0,#0x228]; ret`，即 `return dst->dev->mtu`。
- 官方内核 `Image726.elf`（sha256 `7d6c4071…`）
  - `ip_do_fragment @ 0x67e4e0`：MTU 取 `dst->dev->mtu`（偏移 0x228）或 `dst->ops->mtu`（偏移 0x20），**不读取 RTAX_MTU metrics**。
- 官方 GPL 源 `gpl/bridge2/br_nf_core.c` 与上游 v5.6.3 源一致。

结论：官方 **metric 存储**固定 1500/read-only；官方 **有效分片 MTU** 随桥设备 MTU（`fake_mtu`），是条件行为。

## 3. 我方现状与反事实

- 现状：`dst_init_metrics(&rt->dst, br->metrics, false); dst_metric_set(&rt->dst, RTAX_MTU, br->dev->mtu);`
- 6.18 `ip_dst_mtu_maybe_forward()` 会优先读 `RTAX_MTU` metric。
- QEMU（br0 MTU 1200 / 端口 1500 / 1628B IP）：
  - 现状 canonical：1196/452 —— 与官方有效行为一致。
  - 反事实（固定 1500/read-only，scratch `2e7c0d74…`）：1500/148 —— 与官方有效行为不一致。

因此「按官方存储值对齐」会在 6.18 上引入新的可观测漂移；按 STOP 条款不应用。

## 4. 拟议 diff（NOT APPLIED）

```diff
+static const u32 br_dst_default_metrics[RTAX_MAX] = {
+	[RTAX_MTU - 1] = 1500,
+};
+
 void br_netfilter_rtable_init(struct net_bridge *br)
 {
 	struct rtable *rt = &br->fake_rtable;
 
 	rcuref_init(&rt->dst.__rcuref, 1);
 	rt->dst.dev = br->dev;
-	dst_init_metrics(&rt->dst, br->metrics, false);
-	dst_metric_set(&rt->dst, RTAX_MTU, br->dev->mtu);
+	dst_init_metrics(&rt->dst, br_dst_default_metrics, true);
 	rt->dst.flags	= DST_NOXFRM | DST_FAKE_RTABLE;
 	rt->dst.ops = &fake_dst_ops;
 }
```

## 5. 回滚

无变更，无需回滚。反事实 scratch 件仅存于 `work/kernel149/w4b2/metrics_scratch/` 与 `initrd-w4b2-metrics1500.cpio`，不进入晋级。

## 6. 若主 agent 仍要求存储级对齐

必须同时处理 6.18 metric-first 取值（例如改 `ip_dst_mtu_maybe_forward` 的取用顺序，或为 fake rtable 提供专用 dst_mtu 语义），否则会得到 §3 的 1500/148 漂移；该改动涉及内核树，超出本波 bridge2 冻结模块范围，需另立 S-1 条目。

## 7. 证据索引

- `rea_evidence/metrics_563/`（read-bytes / instructions / 上游 v5.6.3 源，逐文件哈希见 `SHA256SUMS`）
- `work/pseudocode/lib__modules__5.6.3__net__bridge__bridge2/functions/{0x10f64c,0x10f640}.c`
- `work/kernel726/pseudo_core/functions/0x67e4e0.c`
- `work/kernel149/w4b2/evidence/row_metrics_final2.txt`、`row_metrics_counterfactual1500.txt`
- 主报告：`metrics_packaging_20261207.md`

（完）
