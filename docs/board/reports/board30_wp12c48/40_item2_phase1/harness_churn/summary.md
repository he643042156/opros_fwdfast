# S-11r3 punt harness summary

- backend: `board`
- bridge MAC: `02:11:22:33:44:55`
- port: `lan2`/`eth2`, inject: `lan3`/`eth3`
- MIB supported: `True`; GSW debugfs: `True`

## arm `churn`
| metric | value |
|---|---:|
| iterations | 50 |
| frames | 200 |
| punt ok | 200 (100.00%) |
| Wilson 95% CI | [0.9812, 1.0] |
| iterations all-ok | 50 |
| first failure iteration | None |
| hop counts | `{"delivered": 200}` |
| by frame idx (ok/total) | `{"0": [50, 50], "1": [50, 50], "2": [50, 50], "3": [50, 50]}` |
| MIB drop deltas | `{"policy drop packet": 0, "custom drop packet": 0, "rx drop": 0, "rx filtering": 0}` |
| FDB source present frames | 200 |
| ATU snapshots | {"snapshots": 20, "br_absent": 20, "br_entries": 0, "br_on_gsw_port": 0, "br_on_cpu": 0, "src_on_gsw_port": 20, "mfc": {"0x44444400": 20}, "unu_ffp": {"0x44": 20}, "regs": {"port2.matrix=0x00000040": 20, "port2.pcr=0x00400000": 20, "port2.pmcr=0x0005e30b": 20, "port2.psc=0x000fff00": 20, "port2.ppbv1=0x00010000": 20, "port2.pvc=0x810001c0": 20, "port2.ssp=0x0000ffff": 20, "port3.matrix=0x00000040": 20, "port3.pcr=0x00400000": 20, "port3.pmcr=0x0005e30b": 20, "port3.psc=0x000fff10": 20, "port3.ppbv1=0x00010000": 20, "port3.pvc=0x810001c0": 20, "port3.ssp=0x0000ffff": 20, "port6.matrix=0x0000001c": 20, "port6.pcr=0x001c0001": 20, "port6.pmcr=0x0005e33b": 20, "port6.psc=0x000fff10": 20, "port6.ppbv1=0x00010000": 20, "port6.pvc=0x00000120": 20, "port6.ssp=0x0000ffff": 20}} |
| elapsed sum (s) | 748.9 |

