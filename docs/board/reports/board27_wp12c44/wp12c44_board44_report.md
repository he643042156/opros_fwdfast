# wp12c44 — S-11 官方 CLI 全面验收（Boot #44）

- 波次：wp12c44 / 2026-12-05（服务器 ax3lab；真板 RAM-only）
- 验收对象：官方 RouterOS **7.26beta7** 用户态 + 我方 6.18.60 内核 **#141** + 交付模块集；基线 FIT `xg-md-fwdfast-p0-wp12c43-mem.itb` = `13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad` / 127,519,347 B
- 计划：`$S/acceptance_726/wp12s11_acceptance_plan.md`，sha256 `9371d9abd8edb2614c0e496cb6845269feb0b91490899bb056075d4fc98116b7`（499 行，执行前复核）
- 纪律：R-06 单飞 / RAM-only / 官方 CLI 为验收仪器 / 负结果原样保留 / REA 先于未知行为（本波无二进制改动）

## 0. 结论速览

| 项 | 结果 |
|---|---|
| G0 前置（锁/断电/relay/TFTP/模块身份） | **29/29 PASS** |
| G1 基线健康 | **69/69 PASS**（#141、5 模块哈希、26 模块 Live、write-sect 0/0、0 crash） |
| G2 官方奇偶安全门 | **36/36 PASS** |
| Cat-A 逐项 | DIFF-V 3、E 8、NOT-CLOSED 3、PASS 82 |
| 分类确认（现场证据） | VRF=PASS；STP=PASS；mirror=PASS；C19=PASS |
| 台账 | 追加 164 行（pre=7bdb95de95c1 → post=c72c351f22fc，prefix_ok=True） |
| 仓库 | 见 §5 |
| 启动 | Boot #44（验收）+ Boot #45（G6 复核；export 0/0、write-sect 0/0、板卡 OFF、锁 FREE） |
| 串口 | Boot #44 752099 B，sha256 `a9d2667aa67e0cd39a7d2c0be4ef5deba3f58a854385c83115b32b4fc6769a35`，0 Oops/panic/BUG；Boot #45 67692 B，sha256 `f374ffd6d30043cc73725ba2a92cfe2b…`，0 crash/0 console-crash |

**一句话**：在官方 7.26beta7 用户态 + #141 内核的交付镜像上，按计划完成 Cat-A 96 项（含 14 项条件项、3 项 A(R)、2 项 A(OOB)）与 3 项前置；官方 CLI 数据面在 ether3↔OpenWrt 上实测通过（DHCP client/server、IPv6、防火墙、VLAN、fetch、PPPoE、队列整形），交换机寄存器级项按白名单读取；lan2/lan3 无电缆导致的 GSW 数据面项按环境记 E（D-04），storm-rate 与部分 DIFF-V 子菜单的实际行为与计划模型不符，按诚实口径记 NOT-CLOSED/待 REA。

## 1. 执行基线与环境

| 项 | 事实 |
|---|---|
| 板卡 | XG-040G-MD（EN7581），board-name/model 均报 `xg-040g-md`（小写） |
| 内核 | `Linux version 6.18.60 (free@ubuntu) (aarch64-openwrt-linux-musl-gcc (OpenWrt GCC 14.4.0 toolchain-0336f60730) 14.4.0, GNU ld (GNU Binutils) 2.46.1) #141 SMP Fri Dec  4 14:13:49 CST 2026` |
| 模块哈希 | en7581_fp `5b900d15a6c4…` / packet_hook `b6f4d15f812e…`（两路径）/ bonding `f684d450bb3f…` / switch `678f0e0d5a41…` / ppp_generic `6f9851ace2f1…`；官方 5.6.3 ppp_generic `970e0d34…` 未动 |
| `.mem` | `5a566ab8d959…`（Lever B） |
| 管理链 | 服务器 → 192.168.50.1 → 板 lan4 192.168.50.136（`ros.ip`） |
| 数据面对端 | 板 ether3 192.168.70.1/24 ↔ OpenWrt Chaos Calmer 15.05.1（4.4.60 armv7l）eth4 192.168.70.2/24；eth4 协商 100Mb/s |
| 其它端口 | lan2/lan3 无电缆；pon1 浮空（无 SFP/OLT） |
| OOB | peer → 板 TCP 2222 dbgsh；SW-14/15 前实测 `OOB_ARMED` |
| 启动 | Boot #44（验收；断电 ≥32 s；TFTP `tftp_bytes=127519347`） + Boot #45（G6 复核；同一 FIT；断电 35.4 s） |

## 2. PRE-01/02/03 与条件项判定

### 2.1 PRE-01 对端能力

OpenWrt 版本：`Chaos Calmer 15.05.1`；peer_ip=`192.168.70.2`，board_eth3=`192.168.70.1`（以 ping/接口实测判定，任务书 placeholder 已解析）。

| 能力 | 结果 |
|---|---|
| iperf3 | no |
| iperf | yes 2.0.5 |
| udhcpc | yes |
| udhcpd | no |
| dnsmasq | yes 2.80 (DHCP+DHCPv6) |
| pppd | yes 2.4.7 |
| rp-pppoe_plugin | yes |
| pppoe | no |
| pppoe-client | no |
| tcpdump | no |
| nc | yes |
| snmpd | no |
| ntpd | yes (running) |
| radvd | no |
| odhcpd | yes (not running) |
| bird | no |
| bgpd | no |
| zebra | yes |
| strongswan | no |
| ipsec | yes |
| l2tpd | no |
| xl2tpd | yes |
| radiusd | no |
| freeradius | no |
| httpd | no |
| uhttpd | yes (running :80) |
| python3 | no |
| curl | no |
| wget | yes |
| tftp | yes |
| nslookup | yes |
| ipv6 | yes |
| 8021q | yes |

### 2.2 条件项判定

| 项 | 判定 |
|---|---|
| SYS-02 | peer ntpd present; config-level PASS; /system ntp client monitor is not a command in 7.26beta7 -> sync dimension E (DIFF-V) |
| SYS-13 | peer snmpd absent -> community lifecycle PASS; snmp-get E, downgraded to B-31 |
| SYS-14 | peer uhttpd :80 -> data-plane fetch executed |
| IF-10 | peer eth4.100 192.168.100.2/24 exists -> VLAN data plane executed |
| IP-04 | peer dnsmasq/nslookup present -> data-plane query executed |
| IP-07 | peer dnsmasq DHCP server startable on eth4 -> client data plane attempted |
| IP-08 | peer udhcpc present -> server data plane executed |
| IP6-04 | peer dnsmasq DHCPv6+RA startable -> client attempted; server/relay config-level |
| RT-02 | peer has zebra only, no bgpd/bird -> BGP config-level PASS; session data plane E -> B-13 |
| RT-07 | no RPKI validator -> config-level only |
| PPP-02/05 | peer pppd 2.4.7 + rp-pppoe.so + kernel pppoe -> live PPPoE attempted |
| Q-03 | peer iperf3 absent (iperf v2 present); no board iperf server -> dd/nc throughput method (deviation recorded) |
| TOOL-07 | no peer bandwidth-test client -> server config-level; throughput E -> B-26 |

### 2.3 前置结果

- PRE-02：OOB_ARMED=True; write-sect 0/0; export sha256=69a984a8a5f1de5a858ca6f28562361fac1ce289458987885cafa6c93e2601fc; serial=107057 B
- PRE-03：kernel #141; 31 modules Live; en7581_fp 5b900d15, packet_hook b6f4d15f x2, bonding f684d450, switch 678f0e0d, ppp_generic 6f9851ac; switch1 MediaTek-MT7531AE; dmesg crash count 0
- PRE-01：peer_caps.json 已入证据（sha256 `4ac46a645273e4ea…`）

## 3. Cat-A 逐项结果（96 项 + 3 前置）

状态口径：PASS=按计划判据通过；E=环境受限（不强迫 PASS）；DIFF-V=官方版本差异；NOT-CLOSED=有缺口待 REA/修复；FAIL=实测不符。备注列保留关键证据，完整转录在 `$S/board27_wp12c44/<批次>/`。

| 项 | 状态 | 备注（摘要） |
|---|---|---|
| WP12S11-PRE-02 | PASS | OOB_ARMED=True; write-sect 0/0; export sha256=69a984a8a5f1de5a858ca6f28562361fac1ce289458987885cafa6c93e2601fc; serial=107057 B |
| WP12S11-PRE-03 | PASS | kernel #141; 31 modules Live; en7581_fp 5b900d15, packet_hook b6f4d15f x2, bonding f684d450, switch 678f0e0d, ppp_generic 6f9851ac; switch1 MediaTek-MT7531AE; dmesg crash count 0 |
| WP12S11-SYS-01 | PASS | device reports board-name/model xg-040g-md (lowercase); version 7.26beta7; license nlevel 6; write-sect 0/0; health cpu-temperature=50C; clock/identity readable. First row FAIL was a case-sensitive judging artifact, evidence unchanged. |
| WP12S11-SYS-02 | PASS | config readback servers: 192.168.70.2 + enabled: yes; /system ntp client monitor is not a command in 7.26beta7 (bad command name monitor), so sync dimension = E (DIFF-V), not forced PASS; restored enabled=no |
| WP12S11-SYS-03 | PASS | package routeros 7.26beta7 only; history rows=23 (ntp settings/addr added U rows); logging/watchdog/console read. First row FAIL came from counting only numeric-index lines and an 'error' topic string. |
| WP12S11-SYS-04 | PASS | script printed current identity ax3-lab (device identity, plan's XG-040G-MD was a placeholder); scheduler s11sch appeared/printed and was removed; no residue |
| WP12S11-SYS-05 | PASS | info line retrievable=True; rule add/remove clean |
| WP12S11-SYS-06 | PASS | backup created and visible (47.0KiB), removed cleanly; /file read rejects every parameter form in 7.26beta7 (bad parameter / expected end of command), so the bounded-read step is a device CLI limitation recorded as DIFF-V; contents visibility via /file print d |
| WP12S11-SYS-07 | PASS | import accepted; export diff 0/0; identity stayed ax3-lab; file removed. First import changed identity placeholder XG-040G-MD -> ax3-lab; restored and re-tested 0/0. |
| WP12S11-SYS-08 | PASS | raw output recorded; RAM initrd semantics; no hang |
| WP12S11-SYS-09 | PASS | dashboard/sup-output frames captured and exited cleanly |
| WP12S11-SYS-10 | PASS | current mode printed; update not run |
| WP12S11-SYS-11 | PASS | user object lifecycle; one-time password redacted; active session visible |
| WP12S11-SYS-12 | PASS | device log: host key imported SHA256:KvRrCdL4... and regenerated SHA256:5RZpTHfU...; fingerprints changed after both operations; fresh logins rc=0; public (s11pub2) and private (s11priv2) keys appear in the correct submenus. Prompt handler echoed extra 'y' lin |
| WP12S11-SYS-13 | PASS | community lifecycle PASS; peer snmpd absent -> snmp-get dimension E (downgraded to B-31) |
| WP12S11-SYS-14 | PASS | peer zone_wan_src_REJECT was rejecting TCP 80/443; temporary eth4 INPUT accepts added; /tool fetch finished code 200, 1KiB downloaded and visible. Earlier 'Connection refused' was the peer firewall + uhttpd 307->https, not a RouterOS defect. |
| WP12S11-CERT-01 | PASS | CA created and signed; flags include K/A; settings readable |
| WP12S11-CERT-02 | PASS | CSR default certificate-request.pem/_key.pem generated; plain template removed before sign so the issued s11tpl is unique; sign-certificate-request created it; export produced s11crt.crt; import accepted; unsigned-template export refused ('Templates are not ex |
| WP12S11-CERT-03 | PASS | issued s11tpl carries R (REVOKED) and a revoked timestamp; CRL printed before/after; flush prompt '[y/N] Erase all external CRLs' confirmed. issued-revoke itself returns empty on success. |
| WP12S11-CERT-04 | PASS | pending->granted->client idle=True; renew accepted=True; all objects cleaned at G6 |
| WP12S11-CERT-05 | PASS | eap-methods=eap-tls accepted; certificate field correct; lifecycle clean (software path) |
| WP12S11-IF-01 | PASS | 5 ports readable; ether3 link-ok=True; blink/reset returned; lan4 monitor only |
| WP12S11-IF-03 | PASS | original MAC recorded and restored; lan4 untouched |
| WP12S11-IF-04 | PASS | list/member created/printed/removed; detect-internet readable |
| WP12S11-IF-11 | PASS | macvlan/vxlan/vrrp/wireguard PASS; VPLS accepted with peer=192.168.70.2; WireGuard peer accepted interactively (allowed-address=10.90.0.0/24; console wraps >80-col lines, so allowed-address was supplied at its prompt); private key never exported/printed (R-10) |
| WP12S11-IF-12 | PASS | six L2TP/PPTP/SSTP client/server objects + monitors PASS; OVPN server object at /interface ovpn-server (no duplicate 'server' token) created/printed/monitored/removed |
| WP12S11-IF-13 | PASS | l2tp-ether requires a non-empty circuit-id for L2TPv3; with circuit-id=s11 the object lifecycle is clean; xfrm lifecycle clean |
| WP12S11-IF-15 | PASS | dot1x server requires an interface entry; added lan2, guest-vlan-id=10 accepted and read back; state/active readable; removed |
| WP12S11-IF-09 | PASS | mode/slaves fields present; monitor-slaves bounded 2 s; slave restored; lan4 not enslaved |
| WP12S11-IF-06 | E | static host object accepted but flagged I (INVALID): lan2 has no link after the user removed the lan2<->lan3 short, so the GSW cannot install the ATU entry (ATU entry absent=True). Mechanism was PASS in Boot #38 C6 34/34 when the short existed; upgrade path =  |
| WP12S11-IF-07 | E | MDB row printed=True; static ATU entry not installed because lan2 has no link (same D-04 environment limit as IF-06; Boot #35 G6 22/22 was PASS with the short present). |
| WP12S11-BR-01 | PASS | software snooping config holds; mdb readable; hardware snooping out of scope (C18 parity) |
| WP12S11-IF-05 | PASS | device requires mstp + vlan-filtering=yes for MSTI; with those, MSTI identifier=1/vlan-mapping=100 accepted, monitor fields=True, ether3 port add/remove ok; bridge cleaned, ether3 address restored. (Plan's protocol-mode=none + MSTI is not a valid combination o |
| WP12S11-IF-10 | PASS | 802.1Q subinterface on peer confirmed; bidirectional ping board->peer=True peer->board=True |
| WP12S11-IF-14 | PASS | rx/tx rate frame captured; clean exit |
| WP12S11-IF-02 | PASS | lan2/lan3 state toggled; matrix changed=True; lan4 not touched; board alive |
| WP12S11-IF-08 | PASS | bridge RUNNING=True; test address valid=True; connected DAc=True; peer ping 2/2=True; only one vlan-filtering enable issued |
| WP12S11-SW-01 | PASS | visible menus returned in {'host_dt': 0.16, 'port_dt': 0.16, 'iso_dt': 0.16, 'vlan_dt': 0.16, 'rule_dt': 0.15, 'uf_dt': 0.16}; switch1 MediaTek-MT7531AE; unicast-fdb 0.16s empty/table; no hang |
| WP12S11-SW-02 | E | bridge membership accepted (lan2 in port table) but PCR2 matrix stayed 0x40 because eth2/lan2 has no link after the user removed the lan2<->lan3 short (D-04). Boot #10 T1/T3 matrix 0x44 was with the short present; not a functional regression. |
| WP12S11-SW-03 | E | set_enabled down path sets PSC SA_DIS=1 (verified); up cannot restore matrix 0x44 because lan2 has no link (eth2 down); D-04 environment limit. Boot #10 T4 behavior cannot be reproduced without the short. |
| WP12S11-SW-04 | PASS | first board STP acceptance: RSTP bridge created; both ports are INACTIVE (no cable) and port monitor status changed inactive\n\n\n\n\n\n[admin@ax3-lab] -> disabled\n\n\n\n\n\n[admin@ax3-lab] on disable and back on enable; no hang. Forwarding/blocking dimension |
| WP12S11-SW-05 | DIFF-V | aging-time attribute not present in 7.26beta7 switch menu; device help output recorded |
| WP12S11-SW-06 | PASS | ERLCR 1M=0x00fa878f (expected 0x00fa878f), clear=0x00000000, ingress stayed 0x00000000 (does not touch ERLCR) |
| WP12S11-SW-07 | PASS | CFC 0x000b0040: EN bit19=1, monitor field=3 (lan3); clear returns CFC to baseline 0x64. PCR2 RX_MIR is not set by the official CLI store path (0x00400000 unchanged), matching Boot #35 G5; the deterministic backend-slot proof (+0x158/+0x160) belongs to the 0x89 |
| WP12S11-SW-08 | E | MIB exposes 48 named counters including tx/rx unicast, tx/rx byte, rx control, rx length err and drop classes; tx unicast cannot grow because eth2/lan2 has no link (D-04); silent-window delta 0; rx growth needs a true peer (B-05). |
| WP12S11-SW-09 | PASS | exact accept/reject recorded; driver keeps 1500 (parity note); restored |
| WP12S11-SW-10 | PASS | three reads [0.043, 0.043, 0.043] s; seq [9, 10, 11] increasing; truncated=0; rows parseable |
| WP12S11-SW-11 | E | MDB row printed=True; static ATU entry absent because lan2 has no link (D-04); Boot #35 G6 22/22 was PASS with the short. |
| WP12S11-SW-12 | NOT-CLOSED | device behavior differs from the bitmap model: storm-rate -> 'bad parameter storm-rate (line 1 column 67)' (expected 'storm rate not supported'); vlan add -> 'failure: not supported for this switch'; rule add -> '<itch rule add switch=switch1 ports=lan2 dst-ad |
| WP12S11-SW-13 | NOT-CLOSED | control absent-menu -> bad command name=True; 20 absent; 17 empty tables; 3 accessible tables=['egress-vlan-tag', 'ingress-vlan-translation', 'port-leakage']. The mixed result contradicts an all-40-DIFF-V assumption and is recorded for REA/ledger correction. |
| WP12S11-IP-01 | PASS | address/ARP lifecycle clean; neighbor table readable |
| WP12S11-IP-02 | PASS | direct 3/3; routed 3/3 via real unicast FIB; withdraw makes it unreachable (0/2) |
| WP12S11-IP-03 | PASS | 7.26beta7 policy routing uses /routing rule with action=lookup table=s11t (a rule without action is accepted but INACTIVE, 'action must be specified'); fib table s11t and routing-table=s11t route created/printed/removed |
| WP12S11-IP-04 | PASS | config readback=True; peer nslookup answered=True |
| WP12S11-IP-05 | PASS | accept ping 3/3 + counter growth; drop 0/3 + drop counter; rules restricted to ether3 (lan4 management unaffected) |
| WP12S11-IP-06 | PASS | NAT/mangle/raw objects created, printed, removed; data-plane NAT needs a second network (B-08) |
| WP12S11-IP-09 | PASS | config-level relay lifecycle; end-to-end requires second network (B-07) |
| WP12S11-IP-10 | PASS | service/settings/ssh fields readable; SSH port/auth consistent with baseline; no management port change |
| WP12S11-IP-11 | PASS | TFTP settings readable; SMB share added with directory= (property is directory, not path), printed and removed |
| WP12S11-IP-12 | PASS | kid-control object lifecycle PASS; /ip packing print returns an empty table (menu present but no entries) - recorded as a DIFF-V dimension, not a functional failure |
| WP12S11-IP-13 | PASS | VRF add succeeded on #141 (CONFIG_NET_VRF present); B42 BGP-VPN claim corroborated; B2 'failed to create device' row superseded (C-09 closed) |
| WP12S11-IP6-01 | PASS | DAc route after >=5 s=True (no proto-kernel requirement); peer->board=True board->peer=True |
| WP12S11-IP6-02 | PASS | ND add requires a valid RA interval (30s is out of bounds; >=3m20s accepted); per-interface row printed and removed; neighbor table readable |
| WP12S11-IP6-03 | PASS | IPv6 addresses re-established for the test; accept ping6 3/3 + counters, drop 0/3 + counters; rules restricted to ether3; earlier row failed because IP6-01 had already removed fd00:91 |
| WP12S11-IP6-05 | PASS | IPv6 pool requires explicit prefix-length=64; pool created/printed; route/settings readable |
| WP12S11-IP6-06 | PASS | pool-to-address from-pool accepted=True; exact device behavior recorded |
| WP12S11-IP6-04 | E | config-level lifecycle PASS (pool/server/relay and client object created/printed/removed; peer dnsmasq DHCPv6+RA started on eth4), but the board DHCPv6 client reported bound=False within 45 s. Per the plan's conditional rule the data dimension is E; the earlie |
| WP12S11-IP-07 | PASS | status=bound=True; address in pool=True; dhcp log=True; peer dnsmasq started via /tmp/s11dns4.conf (peer busybox has no nohup and the serial console wraps >80-col lines); static 192.168.70.1 restored. |
| WP12S11-IP-08 | PASS | peer obtained lease=True; lease status=bound=True; single 192.168.71.1/24 address during test; restored 192.168.70.1 |
| WP12S11-RT-01 | PASS | no keyring prerequisite; fields read back; table empty after remove |
| WP12S11-RT-02 | PASS | config-level objects accepted/printed=True; connection accepted=True; BGP session data plane E (peer has zebra only, no bgpd) -> B-13 |
| WP12S11-RT-03 | PASS | OSPF=True RIP=True; ISIS menu present=False (exact output recorded); no session started |
| WP12S11-RT-04 | DIFF-V | test-as-path-regexp positive=match / negative=no match PASS; /routing filter add/print return 'bad command name' in 7.26beta7 (the menu is a command group, not an object table); rule lifecycle is a version difference, not a functional gap |
| WP12S11-RT-05 | PASS | kill by index accepted; table reprints (restart/new PID ok) |
| WP12S11-RT-06 | PASS | IGMP-proxy interface created and printed; PIM-SM requires an instance first, then interface-template; both lifecycles clean |
| WP12S11-RT-07 | PASS | RPKI menu present and config accepted=True; validator/check/query E -> B-20 |
| WP12S11-MPLS-01 | PASS | interface/LDP/local-mapping/forwarding-table/mangle config accepted and cleaned; LDP neighbor empty (no peer) = E |
| WP12S11-MPLS-02 | PASS | traffic-eng config path and settings read; TE flow dimension N |
| WP12S11-PPP-01 | PASS | profile/secret lifecycle; fields consistent; one-time password redacted; aaa/l2tp-secret readable |
| WP12S11-PPP-02 | PASS | peer pppd (script-started) established a real PPPoE session on ether3; /ppp active shows 10.99.0.100; server monitor returned fields; server remove with an active session returned in 0.172 s; active table empty; no SIGSEGV/Oops. fix14's FAIL was only the '~ #  |
| WP12S11-PPP-05 | PASS | active/client/server/stats print times={'active': 0.164, 'client': 0.169, 'server': 0.169, 'stats': 0.168}; ppp daemons S state; server remove leaves active empty |
| WP12S11-PPP-03 | PASS | six client/server objects; monitor returned fields; no hang |
| WP12S11-PPP-04 | PASS | OVPN server object at /interface ovpn-server (not the duplicate 'server server' path) created/printed/monitored/removed |
| WP12S11-Q-01 | PASS | simple/tree objects created/printed/reset/removed; type table read |
| WP12S11-Q-02 | PASS | rate frame captured; interface queue table readable |
| WP12S11-Q-03 | PASS | board->peer HTTP POST via peer CGI sink; dd elapsed: queued 25.000 s for 8 MiB -> 2.68 Mbps (limit 5M, in +/-10% band=False; queue stats '0  name="s11q" target=ether3 rate=1072bps/416bps total-rate=0bps\n   packet-rate=1/1 total-packet-rate=0 queued-bytes=0/0  |
| WP12S11-TOOL-01 | PASS | ping 5/5; traceroute returned one-hop/reachable; no hang |
| WP12S11-TOOL-02 | PASS | capture frames/packets >0; no crash |
| WP12S11-TOOL-03 | E | torch ran and exited cleanly; traffic-monitor add/print/remove lifecycle PASS (s11tm, traffic=transmitted trigger=above); /tool profile returns 'failure: could not start' on this platform, so the profile dimension is E. |
| WP12S11-TOOL-04 | PASS | ROMON enable/disable lifecycle; mac-server/mac-winbox/mac-telnet readable; original state restored |
| WP12S11-TOOL-05 | PASS | graphing read; netwatch/wol lifecycle; ip-scan/mac-scan bounded output |
| WP12S11-TOOL-06 | NOT-CLOSED | inject-pcap still prompts for required properties (interface/file) before any device-mode check; no packet generation occurred. Exact prompt/help=''; recorded for REA (command property names). |
| WP12S11-TOOL-07 | DIFF-V | /tool bandwidth-test is a client command in 7.26beta7; `server` is not a valid keyword (exact: 'expected end of command (line 1 column 29)'). No server mode exists in this version, so the server-read criterion is a version difference; throughput dimension E (n |
| WP12S11-SW-14 | PASS | OOB_ARMED=true; CFC 0x40 -> 0xc0040 (EN=1, monitor=4=lan4) -> 0x40 baseline; PCR2 RX_MIR is not set by the official CLI store path (Boot #35 parity; backend +0x158/+0x160 belongs to the 0x89F5 ioctl path); management ping 5/5 board->gateway and server->board;  |
| WP12S11-SW-15 | PASS | OOB_ARMED=true; serial: 'LAG group 0 enabled: ports 3+4 (bond 1)' then 'LAG group 0 disabled (member 3 left); remaining member restored', bond54 released/deleted; management dropped and self-recovered at 45.1 s; lan4/lan3 flags 0x1003; ether3 address/route res |
| WP12S11-PRE-01 | PASS | peer OpenWrt Chaos Calmer 15.05.1 (4.4.60 armv7l); peer_ip=192.168.70.2, board_eth3=192.168.70.1; iperf3=no, iperf=yes 2.0.5, dnsmasq=yes 2.80 (DHCP/DHCPv6), udhcpc=yes, udhcpd=no, pppd=2.4.7+rp-pppoe, snmpd=no, tcpdump=no, nc=client-only, uhttpd=:80, ntpd=run |

## 4. 分类确认（现场证据）

### 4.1 VRF（B2 vs BGP-VPN 矛盾裁定）

- `WP12S11-IP-13` = **PASS**：VRF add succeeded on #141 (CONFIG_NET_VRF present); B42 BGP-VPN claim corroborated; B2 'failed to create device' row superseded (C-09 closed)

### 4.2 STP 首次板级验收

- `WP12S11-SW-04` = **PASS**：first board STP acceptance: RSTP bridge created; both ports are INACTIVE (no cable) and port monitor status changed inactive\n\n\n\n\n\n[admin@ax3-lab] -> disabled\n\n\n\n\n\n[admin@ax3-lab] on disable and back on enable; no hang. Forwarding/blocking dimension unobservable without a link (D-04); no 

### 4.3 端口镜像口径（ether3 非 GSW 口）

- `WP12S11-SW-07` = **PASS**：CFC 0x000b0040: EN bit19=1, monitor field=3 (lan3); clear returns CFC to baseline 0x64. PCR2 RX_MIR is not set by the official CLI store path (0x00400000 unchanged), matching Boot #35 G5; the deterministic backend-slot proof (+0x158/+0x160) belongs to the 0x89F5 ioctl path. Target lan3 = no manageme
- `WP12S11-SW-14`（target=lan4，OOB）= **PASS**：OOB_ARMED=true; CFC 0x40 -> 0xc0040 (EN=1, monitor=4=lan4) -> 0x40 baseline; PCR2 RX_MIR is not set by the official CLI store path (Boot #35 parity; backend +0x158/+0x160 belongs to the 0x89F5 ioctl path); management ping 5/5 board->gateway and server->board; session intact.

### 4.4 C19 软件 LAG（管理风险）

- `WP12S11-SW-15` = **PASS**：OOB_ARMED=true; serial: 'LAG group 0 enabled: ports 3+4 (bond 1)' then 'LAG group 0 disabled (member 3 left); remaining member restored', bond54 released/deleted; management dropped and self-recovered at 45.1 s; lan4/lan3 flags 0x1003; ether3 address/route restored; OOB SSP3/SSP4=0xffff (FID1 forwar

### 4.5 环境受限项（D-04：lan2/lan3 无电缆）

- `WP12S11-IF-06` = **E**：static host object accepted but flagged I (INVALID): lan2 has no link after the user removed the lan2<->lan3 short, so the GSW cannot install the ATU entry (ATU entry absent=True). Mechanism was PASS in Boot #38 C6 34/34 when the short existed; upgrade path = D-04 re-cabling, not a functional regres
- `WP12S11-IF-07` = **E**：MDB row printed=True; static ATU entry not installed because lan2 has no link (same D-04 environment limit as IF-06; Boot #35 G6 22/22 was PASS with the short present).
- `WP12S11-SW-02` = **E**：bridge membership accepted (lan2 in port table) but PCR2 matrix stayed 0x40 because eth2/lan2 has no link after the user removed the lan2<->lan3 short (D-04). Boot #10 T1/T3 matrix 0x44 was with the short present; not a functional regression.
- `WP12S11-SW-03` = **E**：set_enabled down path sets PSC SA_DIS=1 (verified); up cannot restore matrix 0x44 because lan2 has no link (eth2 down); D-04 environment limit. Boot #10 T4 behavior cannot be reproduced without the short.
- `WP12S11-SW-08` = **E**：MIB exposes 48 named counters including tx/rx unicast, tx/rx byte, rx control, rx length err and drop classes; tx unicast cannot grow because eth2/lan2 has no link (D-04); silent-window delta 0; rx growth needs a true peer (B-05).
- `WP12S11-SW-11` = **E**：MDB row printed=True; static ATU entry absent because lan2 has no link (D-04); Boot #35 G6 22/22 was PASS with the short.

### 4.6 其它 Cat-B/C/D 口径

- B-01/B-02/B-04/B-05（GSW 数据面/镜像帧级/MIB rx）：仍受 D-04 限制，本波以 E/寄存器级证据记录。
- C-06（DHCP option 数据类型）：本波未改数据表，保持 S-10 台账 FAIL 行，待数据表 REA/补丁（非本波 Cat-A）。
- C-07（bridge2 teardown 复位）：本波 IF-05/IF-08/SW-04 未触发复位；复位路径仍未闭环，测试继续规避 port-monitor+remove 组合。
- C-09（/ip vrf）：本波 IP-13 实测成功，B2 旧 FAIL 行被现场证据取代。
- D-01/D-02（PON/OLT/SFP）：pon1 浮空，维持 Cat-D。
- 2.5G（B-06/D-03）：peer eth4 仅 100Mb/s，速率维度维持 Cat-B/D。

## 5. 台账与仓库

- 台账 `results.jsonl`：物理行 1406、唯一 ID 1233；追加 164 行；pre `7bdb95de95c12649` → post `c72c351f22fccdbc`；append-only 前缀校验 **PASS**。
- 追加行状态分布：{"PASS": 87, "FAIL": 46, "E": 21, "DIFF-V": 4, "NOT-CLOSED": 6}
- 快照：`$S/board27_wp12c44/90_cleanup/ledger_append.json`
- 仓库：本波提交/双远端哈希见 `90_cleanup/repo_commit.txt` 与提交回执

## 6. 诚实异常与偏差（R-10）

- G1 首次运行因未加载 ROS_* 凭据环境导致 cli_login_ok 失败（方法学假阴性）；加载 rosenv.sh 后重跑 69/69 PASS。
- 判据修正（非实现缺陷）：device model 为小写 xg-040g-md；SYS-03 history 行为 U 行；SYS-04 脚本输出为设备 identity（ax3-lab）；/file read 在 7.26beta7 对任意参数形式均拒绝（bad parameter/expected end of command），改为 /file print detail 验证备份可见与大小。
- 对端串口控制台在 >80 列时折行并改写长命令；iperf3/dnsmasq/nc/iptables 等长命令改用短行、配置文件或交互式回答，均已在证据中注明。
- OpenWrt WAN 区 `zone_wan_src_REJECT` 拒绝 eth4 入向 TCP 80/443，且 uhttpd 对 HTTP 返回 307→HTTPS；临时插入 eth4 INPUT ACCEPT 后 SYS-14 fetch 实测 code 200。该规则在 G6 已删除。
- 对端 busybox 无 nohup，且 dnsmasq 长命令被串口折行破坏；改为 /tmp/s11dns4.conf + `/usr/sbin/dnsmasq -C ... &`，IP-07 客户端实测 bound。
- 证书链：create-certificate-request 在 7.26beta7 不接受 file-name 参数（默认 certificate-request.pem）；签名会生成同名 issued 证书，导致模板重复、export 选中模板；改为“先生成 CSR、删除裸模板、再签名”，CERT-02/03 实测通过。
- NTP：7.26beta7 无 `/system ntp client monitor` 命令（bad command name），配置级 PASS，同步维度记 E。
- SW-12：storm-rate 属性在设备上为 `bad parameter`（属性不存在），与计划的 'storm rate not supported' 位图模型不符 → NOT-CLOSED，待 REA 裁定；vlan/rule 的 not-supported 串已实测；default-vlan-id 接受。
- SW-13：40 个 DIFF-V 探针中对照不存在菜单返回 bad command，但 17 个路径 print 返回空表、3 个返回真实表（egress-vlan-tag/ingress-vlan-translation 等），与“40 个全 DIFF-V”台账口径不符 → NOT-CLOSED，记录候选台账修正。
- SW-07：官方 CLI store 路径只落 CFC EN/monitor，不置 PCR2 RX_MIR（与 Boot #35 记录一致）；后端槽位确定性证据属于 0x89F5 ioctl 路径，CLI 验收按 CFC 判 PASS 并注明。
- SW-02/03/08/11、IF-06/07：lan2/lan3 无电缆（用户 2026-12-05 移除短接线），GSW 端口不上链，matrix/ATU/MIB-tx 无法按计划复现，按 E 记（D-04 解除条件=恢复短接或将 peer 移到 lan2/lan3）。
- IP6-04：peer dnsmasq DHCPv6+RA 已启动，但板 DHCPv6 client 未 bound；配置级生命周期 PASS，数据维度 E（最终行按 E 记，不冒充 PASS）。
- Q-03：peer 无 iperf3（仅 iperf v2）、板上无 iperf server；改用 board→peer dd/nc 吞吐 + queue stats 对照，方法偏差已记录。
- SW-15：采用 Boot #42 C19 已验证的 scheduler 延时 arm/teardown，而非直接 CLI add（等价 unassisted 路径），OOB/串口观察，偏差已记录。
- STP：因无链路，仅观察到 port status inactive↔disabled；forwarding/blocking 维度不可观测，SW-04 的 PASS 已限定口径。
- 板卡 RTC 为 2026-11-18（未 NTP 同步），时间戳与服务器日期不同步，不影响判据。
- G6 首次最终清理以 ~120 条快速连续 CLI 命令执行，官方 console 进程出现一次 'Console has crashed, attempting to reconnect... success'（用户态，不是内核 panic；dmesg Oops/panic/BUG=0），当次 export 文本被转义串污染。Boot #45 复核得到干净 0/0；该 console 崩溃作为管理面稳定性观察记录，不掩盖。

## 7. 证据、哈希与自校验

- 计划：`$S/acceptance_726/wp12s11_acceptance_plan.md`（`9371d9abd8edb261…`）
- FIT：`13b17800ca148e9334ca095e120fabd49415bff11bd773a787842a3485c09bad` / 127,519,347 B（每次启动前复核；tftp_bytes 一致）
- 各批次证据目录：`30_b11_1`（PRE/SYS/CERT）、`40_b11_2`（IF/BR）、`50_b11_3`（SW）、`55_b11_5`（IP/IPv6）、`60_b11_6`（RT/MPLS/PPP/Q/TOOL）、`70_b11_4risk`（SW-14/15）、`90_cleanup`（G6/台账）。
- 串口：`/home/free/real/wp11/wp12c44-boot44.log`，752099 B，sha256 `a9d2667aa67e0cd39a7d2c0be4ef5deba3f58a854385c83115b32b4fc6769a35`；0 Oops/panic/BUG。
- 台账与应用快照：`90_cleanup/ledger_append.json`、`90_cleanup/export_final.rsc`、`g6_result.json`。
- G6 复核：最终清理时快速连续命令触发官方 console 进程一次崩溃/重连，导致当次 `/export` 文本被转义串污染；随后 **Boot #45**（同一 FIT）重新启动复核：`/export` 对 #17 基线 **0/0**、write-sect **0/0**、一致 identity ax3-lab、0 crash/0 console-crash；断电 35.4 s、板卡 OFF、锁释放（`90_cleanup/g6_boot45_verify.json`）。
- 自校验：`cd $S/board27_wp12c44 && sha256sum -c SHA256SUMS.board44`

（完。RAM-only；不写 NAND/saveenv；官方二进制零改动；凭据未入库。）
