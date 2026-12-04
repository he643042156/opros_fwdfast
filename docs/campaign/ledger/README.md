# cli_test_726 台账快照（Boot #43 / K1）

- 文件：`results.jsonl`（append-only 台账全量只读副本）
- sha256：`7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc`
- 来源：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl`
- 本波追加：`batch=BOOT43` 4 行，全部 PASS —
  `TC-INTERFACE-PPPOE-CLIENT-MONITOR`、`TC-INTERFACE-PPPOE-SERVER-MONITOR`、
  `TC-PPP-ACTIVE`、`XG040G-PPP-LIFECYCLE-001`。
- 追加前 sha256：`0df2f2496f185773efb787102ce13a267946574455d7a0b966980d68d28caa5c`
- 说明：本仓库副本仅作审计快照；源台账以实验服务器为准，且保持 append-only。
  逐行结果与 pre/post 哈希见
  `$S/board26_wp12c43/90_cleanup/ledger_append.json`（服务器侧）。
