# S-11r3 punt harness summary

- backend: `board`
- bridge MAC: `02:11:22:33:44:55`
- port: `lan2`/`eth2`, inject: `lan3`/`eth3`
- MIB supported: `True`; GSW debugfs: `True`

## arm `steady`
| metric | value |
|---|---:|
| iterations | 20 |
| frames | 80 |
| punt ok | 80 (100.00%) |
| Wilson 95% CI | [0.9542, 1.0] |
| iterations all-ok | 20 |
| first failure iteration | None |
| hop counts | `{"delivered": 80}` |
| by frame idx (ok/total) | `{"0": [20, 20], "1": [20, 20], "2": [20, 20], "3": [20, 20]}` |
| MIB drop deltas | `{"policy drop packet": 0, "custom drop packet": 0, "rx drop": 0, "rx filtering": 0}` |
| FDB source present frames | 80 |
| ATU snapshots | {"snapshots": 0, "br_absent": 0, "br_entries": 0, "br_on_gsw_port": 0, "br_on_cpu": 0, "src_on_gsw_port": 0, "mfc": {}, "unu_ffp": {}, "regs": {}} |
| elapsed sum (s) | 166.2 |

