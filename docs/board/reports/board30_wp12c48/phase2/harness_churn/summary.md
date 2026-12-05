# S-11r3 punt harness summary

- backend: `board`
- bridge MAC: `02:11:22:33:44:55`
- port: `lan2`/`eth2`, inject: `lan3`/`eth3`
- MIB supported: `True`; GSW debugfs: `True`

## arm `churn`
| metric | value |
|---|---:|
| iterations | 30 |
| frames | 120 |
| punt ok | 120 (100.00%) |
| Wilson 95% CI | [0.969, 1.0] |
| iterations all-ok | 30 |
| first failure iteration | None |
| hop counts | `{"delivered": 120}` |
| by frame idx (ok/total) | `{"0": [30, 30], "1": [30, 30], "2": [30, 30], "3": [30, 30]}` |
| MIB drop deltas | `{"policy drop packet": 0, "custom drop packet": 0, "rx drop": 0, "rx filtering": 0}` |
| FDB source present frames | 120 |
| ATU snapshots | {"snapshots": 6, "br_absent": 6, "br_entries": 0, "br_on_gsw_port": 0, "br_on_cpu": 0, "src_on_gsw_port": 6, "mfc": {"0x44444400": 6}, "unu_ffp": {"0x44": 6}, "regs": {"port2.matrix=0x00000040": 6, "port2.pcr=0x00400000": 6, "port2.pmcr=0x0005e30b": 6, "port2.psc=0x000fff00": 6, "port2.ppbv1=0x00010000": 6, "port2.pvc=0x810001c0": 6, "port2.ssp=0x0000ffff": 6, "port3.matrix=0x00000040": 6, "port3.pcr=0x00400000": 6, "port3.pmcr=0x0005e30b": 6, "port3.psc=0x000fff10": 6, "port3.ppbv1=0x00010000": 6, "port3.pvc=0x810001c0": 6, "port3.ssp=0x0000ffff": 6, "port6.matrix=0x0000001c": 6, "port6.pcr=0x001c0001": 6, "port6.pmcr=0x0005e33b": 6, "port6.psc=0x000fff10": 6, "port6.ppbv1=0x00010000": 6, "port6.pvc=0x00000120": 6, "port6.ssp=0x0000ffff": 6}} |
| elapsed sum (s) | 448.2 |

