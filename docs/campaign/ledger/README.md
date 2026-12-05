# cli_test_726 台账快照（S-11 验收 / Boot #44/#45）

- 文件：`results.jsonl`（append-only 台账全量只读副本）
- sha256：`c72c351f22fccdbcd8452b471e24928f430ca92148ffbb5f55f7c329542ebdbe`
- 来源：`/home/free/xg-040g-md/fwdfast_rea/work/cli_test_726/results.jsonl`
- 本波追加：`batch=WP12S11` 164 行（含逐项重判/修正行；latest-by-id 以最后
  一行为准），追加前 sha256 `7bdb95de95c126492119f8b9cb35dd80390769cd769457162454b9152475bffc`，追加后 `c72c351f22fccdbcd8452b471e24928f430ca92148ffbb5f55f7c329542ebdbe`；append-only 前缀校验通过。
- 追加状态分布（含中间修正行）：PASS 87 / FAIL 46 / E 21 / DIFF-V 4 /
  NOT-CLOSED 6。
- 追加后台账：物理行 1406、唯一 ID 1233；latest-by-id PASS 552 / E 121 /
  DIFF-V 98 / NOT-CLOSED 4 / FAIL 8（历史 8 行）。
- 说明：本仓库副本仅作审计快照；源台账以实验服务器为准，且保持 append-only。
  逐行结果与 pre/post 哈希见
  `docs/board/reports/board27_wp12c44/ledger_append.json` 与服务器侧
  `$S/board27_wp12c44/90_cleanup/ledger_append.json`。
