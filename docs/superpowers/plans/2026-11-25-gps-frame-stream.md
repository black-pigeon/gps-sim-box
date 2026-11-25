# GPS 整帧与有界导航流实现计划

> 按既有已批准的 T02 设计执行，使用 executing-plans 与测试驱动流程；在当前独立 gps_sim 工程内实施。

**目标：** 从明确提供的 SF4/5 正文生成五子帧整帧和跨页导航流，按卫星信号时间查询导航位及 C/A 码周期位置。

**设计依据：** `../../gps-reference-contract.md`、IS-GPS-200N §20.3.3.5/表20-V/§20.3.3.5.1.2。本文落实帧编排层，不宣称实现完整历书、UTC、电离层、NMCT 或场景引擎。

## 接口与边界

- `gps_lnav_page(sf,page,payload)`：验证 SF4/5 的页号、Data ID、SV ID、8 个24位源字和末字非信息位，返回页面记录。只接受当前支持的 Data ID 2（二进制01）。正文其他位的语义由提供方负责。
- `gps_lnav_dummy(sf,page)`：仅适用于历书页，生成规范要求的 SV ID 0 和交替182位数据；不用于替代 UTC、健康表或 NMCT。
- `gps_lnav_frame(e,t,options,previous,page4,page5)`：复用 SF1–3，拼接同页号 SF4/5，编码五子帧、验证整个30秒时段的星历年龄。
- `gps_lnav_serialize(words)`：子帧逐行、每字MSB先行；不使用 MATLAB 列优先展开。
- `gps_lnav_stream(e,t,options,previous,pages4,pages5,first_page,count)`：25页正文显式输入，页相位显式输入，生成有界流；周边界不重置页相位。每次最多240帧且仍受星历有效年龄约束。
- `gps_lnav_lookup(stream,signal_time)`：输入 `range_model.signal_time`，输出零基导航位号、符号、码周期号及周期内码片相位；不重复应用卫星钟差。结束时刻为排他边界。

## 执行与验证

- [x] 添加测试并观察尚未实现接口导致失败；覆盖页ID映射、dummy交替数据、非法源字、五子帧HOW/校验及MSB序列。
- [x] 实现页面和整帧，复用已验证的字编码；逐字用独立 C 校验参考核对。
- [x] 添加并实现25页/周边界、分块生成等价和时间查询测试；查询容差仅用于浮点时间表示误差，禁止循环过期流。
- [x] 运行完整 MATLAB 回归、主机/ARM检查及公开源码范围检查；保存数值证据，更新进度和能力边界，纳入本地提交。

验证：`make matlab`、`make test`、`make arm` 均通过。只读审查未发现额外阻塞项；时间查询的起点前/终点前一ULP回归先复现失败再修复。数值与范围证据见 `artifacts/m1/gps-navigation-comparison.json`；未推送远程或操作硬件。

所有正文测试模式标记为合成测试数据；通过格式校验不代表其中的历书/UTC等语义有效。当前不访问硬件、不生成RF应用入口，FPGA源码继续保留于本地忽略目录。
