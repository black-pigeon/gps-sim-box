# 前期准备与进入条件

日期：2026-11-25。本轮沿用已确认的 E200＋AD9361／MAX-M8Q 范围，完成离线准备；M0 实物验收仍未完成。

## 已备齐

| 项目 | 文件／证据 | 状态 |
| --- | --- | --- |
| 官方规范 | `reference/specifications.json` | 7 份 PDF 已下载并记录 SHA256、版本、来源及本地缓存路径 |
| GPS 修订 | IS-GPS-200N＋IRN-003＋IRN-004 | 修订适用性须进入电文实现评审，不能只使用原版 N |
| DUT 接入基线 | `docs/dut-max-m8q.md`、`reference/dut/max-m8q-polls.json` | 只读查询帧备好；尚未连接设备 |
| 硬件资料采集 | `config/hardware-inventory.example.json` | 用户确认项已填；实测项为 null，不将参考默认值作为测量结果 |
| 历史场景输入 | `scenarios/gps_static_reference.json` | 固定星历、GPST、人工参考位置和传播假设；无导航电文或发射入口 |
| GPS 实现约定 | `docs/gps-reference-contract.md` | 规定模型/电文共享真值及下一批测试要求 |
| 工具环境 | `artifacts/m0/environment.json` | MATLAB、Vivado、ARM GCC 等 8 类实际探测通过 |

PDF 和提取文本只缓存到 `build/document-cache/`，不提交 Git。公开仓库提供版本与哈希元数据，不要求软件构建者拥有这些缓存。文档修改或重新下载后，先检查 SHA256 及修订页，再更新基线。

## 实物到位时采集

将硬件清单模板复制到 `artifacts/m0/hardware-inventory.json` 后填写，原始照片、串口日志和测量记录放在同一阶段目录。记录操作者、时间、仪器和证据文件名。

1. E200：PCB 版本、器件丝印、时钟来源/实测频率、TX 接口与控制路由。FPGA、约束及详细板级资料仍留在本地忽略目录。
2. MAX-M8Q：完整订货号、MON-VER 原始回复、当前星座与端口配置、供电及天线偏置。
3. 台架：屏蔽/传导连接、线缆和衰减器、隔直器、两个频点的损耗与 DUT 输入参考面。功率档位在测量后冻结。

下一批离线开发可直接进行：星历广播量化、GPS LNAV 及独立电文校验。板卡信息未收齐时，保留采样率、LO、寄存器地址和功率为候选值，不安排 RF 验收。

## 当前不能据此宣称的能力

官方手册不是目标设备读回结果；场景 JSON 不是已经实现的加载接口；历史输入审计不是可定位波形；控制库编译不是完整固件。GPS 电文、北斗、定点、RTL 和实物测试继续按原计划分阶段完成。
