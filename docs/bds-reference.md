# 北斗 B1I/D1 MATLAB 基线

`make matlab-bds` 使用 `/opt/Polyspace/R2020b/bin/matlab`，仅运行离线参考。依据 `reference/specifications.json` 归档的 B1I ICD 3.0，覆盖：

- 名义 GPST ↔ BDT 偏移、纪元和跨周。它不代表 UTC 闰秒处理或广播 GNSS 系统间微小偏差。
- §4.3 和表 4-1 的 63 个 B1I PRN；每一周期 2046 个 0/1 码片。`matlab/tests/b1i-gnss-sdr-0.0.19.sha256` 每行是该 PRN 的 2046 个二进制字节按输出顺序计算的 SHA-256。参考由 GNSS-SDR v0.0.19 `src/algorithms/libs/beidou_b1i_signal_replica.cc` 的未改动 `beidou_b1i_code_gen_int` 生成，`chip_shift=0`，正值归为 bit 1；原文件 SHA-256 `d43319885acbd1b0da0ad6123c0d087ad94b813b95b3ea44b0e9c4fdfd4334a3`。此处只保存参考摘要，不引入其实现到固件。
- §5.1.3 和 §5.2 的 D1 BCH(15,11,1)、首字例外、后续 9 字的交织、每位 20 个 1 ms NH 符号。使用表 5-2 的独立 syndrome 对 2048 种 BCH 输入全覆盖，并核对手工字向量和 NH 极性/位边界。

`bds_d1_subframe` 的输入是已排版的 224 个信息位；当前不生成 D1 星历/SOW/历书字段，不处理 D2 或 GEO 地面相对传播。接入 PS 前还要验证 BDS RINEX、卫星钟差和轨道、字段量化、各星传播时标及跨周，再为 PL 单独建立 B1I 定点/RTL/接收机对照。
