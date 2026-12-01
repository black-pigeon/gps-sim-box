# E200 AD9361 数字接口交接

当前数字 v4：`axi_ad9361` 的 `l_clk` 回接其 `clk`，生成器在独立的 100 MHz FCLK0 域；板壳的四路 DAC 输入和外部 TX 使能均接零，设备树 AD9361 节点禁用。IP 和板约束保存在 `fpga/e200_gnss/`；不要照搬 FPV 工程中面向其他用途的速率、FIR 配置或功放控制。

| 核对项 | 已观测的源码边界 | 后续验收与证据 |
| --- | --- | --- |
| SC16 / DAC 样本 | 私有 `axi_ad9361_tx_channel.v` 的外部输入选择分支取 `dma_data[15:4]`；`axi_ad9361_tx.v` 为 I0、Q0、I1、Q1 独立提供 `valid`、`enable` | 在实际配置核对 data select、I/Q 顺序和 `[15:4]`，用正负端点、单 I、单 Q、交替序列和同频正反转复数序列验证，不在调用侧重复截位；未使用通道为零。 |
| 时钟和 CDC | FCLK0 数字 v4 的样本 strobe 与 AD9361 的 `l_clk` 不同域，不能直接拿 strobe 驱动 DAC 端口 | 明确消费时钟和实际 DAC 采样率、插值级数及频谱预算。若时钟独立，FIFO 只吸收短时相差，长期时钟速差还须用共同参考、消费驱动或采样率转换处理。以时钟偏差、复位次序、空满、故障注入和持续水位为准。 |
| 外部 LVDS 时序 | 当前 pin 约束和 `rx_clk` 保留板壳默认，尚无目标模式的板级 I/O 延迟签核 | 根据实装 PCB、实测参考源/频率、端口模式及参考手册 UG-570 计算 FB_CLK 对 TX 数据/帧的建立保持预算，核对板线延迟，保留约束、STA 和数字 BIST/回环结果。 |
| 故障行为 | v4 PL 终态 IQ 置零，尚未接入 DAC 及 PA | 在 DAC 域验证复位、空 FIFO、会话退出、重新上电均默认静音；用固定数字模式验收后再验收封闭台架传导链路。 |

实物记录填入 `config/hardware-inventory.example.json` 的本地副本，至少要有 PCB 丝印/版本、参考时钟测量、TX1 连接器和路由证据、PA/射频开关极性及夹具校准。当前不将这些未测项目填为默认值，也不依据数字 IQ 验收判定 RF 通过。

`make -C firmware ad9361-tx-sim` 使用 Vivado 2022.2 XSim 和项目私有 ADI TX 核。它用两路独立仿真时钟，经真实控制寄存器写入选择模式，验证 SC16 正负端点、单 I／单 Q、12 位映射、TX1 I/Q 同节拍、TX2 和 ZERO 模式置零。仿真还确认 `dac_dunf` 只上报欠载状态：在外部输入模式下，拉高 `dac_dunf` 并不会把正在送入的数据变成零。因此后续外部源必须在 DAC 域实现确定的静音门控。这项仿真不验证 AD9361 LVDS 管脚串行化、板上时序、采样率转换或实际射频。

## 第一阶段：DAC 输入桥联仿与综合

私有 `gnss_dac_bridge` 用异步 FIFO 从生产端接收 `{Q[15:0], I[15:0]}`，保留 16 位直至 ADI 核。写入只在 `valid && ready` 时发生；DAC 侧预填且 I/Q 都选择外部输入后才接受启动。启动后的第一个成对请求保持静音以对齐 ADI 的内部流水线，后续每个成对请求消费一对样本。停止、欠载、失去外部输入选择或 I/Q 请求不配对时，桥的应用输入立即置零并结束会话；复位清空 FIFO 后才可再次启动。桥不驱动 PA，也不能撤销已进入 ADI 核流水线的样本。

- `make -C firmware ad9361-dac-bridge-sim`：异步 7 ns / 10 ns 时钟；仿真复现了 ADI 顶层对公开 DAC 请求增加的一拍，测试配置每四个 DAC 时钟请求一对。固定数据覆盖有符号端点、单 I、单 Q；从桥到真实 ADI TX 子核逐对核对高 12 位及 TX2 零输出，验收预填、背压、停止、欠载、I/Q 请求异常及复位后重启。停止和欠载后另检查 ADI 子核输出最终归零。
- `make -C firmware ad9361-dac-bridge-synth`：Vivado 2022.2 对 `xc7z020clg400-2` 独立综合，检查无黑盒。不含全顶层布局布线、板时钟和 LVDS 时序签核。
- 日志：`build/e200-ad9361-dac-bridge/simulation.log`、`build/e200-ad9361-dac-bridge/synthesis/synth.log`。此构建不生成可启动固件；当前板级连接、设备树和 SD 镜像均未改动。

## 第二阶段：独立 TX 台架档

根据 [FPGA 分层与 FPV 时钟参考](e200-fpga-layout.md)，`v4-tx-bench` 在手写顶层把固定向量经 DAC 输入桥送入 TX1。BD 只增加控制 GPIO、ADI 接口引出和同一 `l_clk` 域的 TX/RX1 ILA。GPS/北斗 IQ 没有接到该档的 DAC；台架档禁用 ADI 内部 DDS，TX2 的应用输入和 `enable`、`txnrx`、`tx_amp_en1` 保持原绑线。正常 v4 不使用这项改动。

`make -C firmware fpga-tx-bench-sim` 用缩短的序列检查顺序、限长、撤销、链路异常、停钟超时及陈旧 `DONE` 后不能误完成。另按 100 MHz FCLK0、245.76 MHz DATA_CLK 和每四个 DAC 时钟请求一对的模型跑完整默认配置，4096 对全部吻合，首末样本间隔 66.650 µs（日志在 `artifacts/e200-tx-bench/xsim-production/simulation.log`）。`make -C firmware fpga-tx-bench` 单独生成 XSA、LTX 和实现报告，不生成或更新 SD 镜像。

- 首版布线在组合控制到 DAC 异步复位同步器处报告两条 `CDC-10`。ARM、超时和复位现在先在 FCLK0 寄存；DAC 控制与桥共用同一个 DAC 域复位，且等 FIFO 读端解除复位。新回归在 FCLK0 两个采样边沿之间注入短 ARM 脉冲：旧实现会错误清除活动状态，新实现必须继续按原序完成整段。正常撤销和 FCLK0 失时钟监督仍分别检查。
- GPIO `0x43c60000` 的第一通道命令上电为零；命令 bit 0 为 ARM。第二通道的状态高 16 位为 `0x5458`，低位 `[6:0]` 为可启动、超时、欠载、故障、完成、活动、ARM。清除 ARM 后等可启动再开始新一次会话。FCLK0 在 `l_clk` 停止时仍可监督超时（100 MHz 下约 10.49 ms）。
- ILA `probe0` 为 TX `{Q,I}`，`probe1[3:0]` 为 `{FAULT,DONE,ACTIVE,TAKE}`，其后是 DAC I/Q 请求、RX1 I/Q 和各自的有效标记。1024 深度适用于核对局部相位、符号和顺序，不能替代全长计数。以 `TAKE` 对齐 TX 样本，以 RX I/Q 同时有效和实测延迟对齐回环数据。
- `make -C firmware tx-bench-spi` 使用既有内核构建目录生成 `firmware/build/e200-tx-bench-spi/module/spidev.ko` 和 `firmware/build/e200-tx-bench-spi/ad9361-tx-bench.dtbo`。离线合并仅在 SPI0/CS0 加入真实 `adi,ad9361` 节点；原 PL ADI 节点仍禁用，DTB 和内核哈希不变。模块为 ARM ELF32，`5.15.0-xilinx` vermagic，全部 40 个导入符号 CRC 与该内核构建一致。运行时须显式绑定；模块与叠加文件均不进入启动镜像，也不会初始化 AD9361。

最终候选在 `build/e200-tx-bench-fixed/`。XSA 含位流和 HWH，另有 LTX 和校验和；GP0 地址只新增 `0x43c60000`。现有约束下 FCLK0 建立/保持余量 `+0.082/+0.011 ns`，`rx_clk`（4.069 ns 周期）为 `+0.133/+0.041 ns`。两条台架 `CDC-10` 已消除；保留 `CDC-6`，涉及分别同步的独立状态标志，状态字没有跨域原子更新保证。XPM FIFO 指针的总线偏斜检查通过。布线后确认 `enable`、`txnrx` 和 `tx_amp_en1` 焊盘驱动均为数字低；实际硬件极性、模拟隔离和外部 LVDS I/O 延迟未签核。其余板壳/ADI 原有 CDC 和设计告警仍需在最终硬件签核中处理。

## 第三阶段：AD9361 初始化与板上 LVDS 校验

E200 实测已通过。原 SPI 试验读到 `0xff`；使用 EMIO14（Zynq GPIO 偏移 68）拉低 RESETB 30 ms 后释放，Mode 0 读到 `0x85`，改用与 `fpv_capture` 一致的 SPI Mode 1 后连续三次读到 `0x0a`（AD9361 Rev 2）。对照见 `artifacts/e200-lvds/spi/board.log` 和 `board-mode1.log`。

独立诊断 `e200-lvds-check` 使用既有 E200 no-OS 配置：SPI 1 MHz、40 MHz 外部参考、LVDS 2R2T/FDD，TX1/TX2 均设 89.75 dB 衰减并读回确认。初始化扫 25、40、61.44 MS/s，两个方向在三档的共同通过窗口均非空；原 v4 与台架候选均读回 RX 延时 `0x20`、TX 延时 `0x40`。随后在 30.72 和 61.44 MS/s 各独立检查 1 秒 RX PRBS 和 1 秒 TX→芯片→RX 内部数字回环。ADC 取引脚数据，应用 IQ 不参与。四路 I/Q 在各正常检查中均未报告 PN 失锁或错误；切掉测试序列后四路均报告异常，排除了状态恒读零。

- 原数字 v4：`artifacts/e200-lvds/baseline.oHS5kY/board.log`。
- TX 台架候选：`artifacts/e200-lvds/bench.pD0oWj/board.log`。候选仅经 FPGA Manager 临时加载，固定 IQ 的 ARM 保持清零。结束时回读 BIST 和内部回环关闭、DAC 四路选零、TX LO 下电；随后恢复经 SD 只读校验的原 v4，确认 `state=IDLE`、同一 boot ID、临时 SPI 节点与模块已移除。未写 SD。

复跑前先构建临时 SPI 文件和 ARM 诊断，默认 SSH 目标为台架 E200。`--baseline` 使用当前数字 v4；`--bench` 临时加载并恢复位流，需已有 `build/e200-tx-bench-fixed/` 和数字 v4 基线包。两个档均需含 `status-v4` 的诊断 `gnss-ps`（默认取 DMA 诊断构建，或用 `E200_LVDS_PS` 指定）。

```sh
make -C firmware tx-bench-spi
cmake -S . -B build/e200-lvds-arm \
  -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake \
  -DGNSS_TESTS=OFF -DGNSS_RADIO=ON -DCMAKE_EXE_LINKER_FLAGS=-static
cmake --build build/e200-lvds-arm --target e200-lvds-check
tools/e200/run-lvds-check.sh --baseline
tools/e200/run-lvds-check.sh --bench
```

这次 PN 校验不覆盖应用 DAC 输入桥、模拟射频链路、长期误码、温度裕量或外部 I/O 时序签核。

## 第四阶段：固定 IQ 经 DAC 输入桥与芯片数字回环

私有 `v4-tx-loop` 档保留独立的固定向量发生器。手写顶层在同一 DATA_CLK 域记录 FPGA DAC 输入、芯片回环返回的 RX1 以及请求、有效、停止标志。每档发出 4096 对，重复四相向量 `(+2048,0), (0,+2048), (-2048,0), (0,-2048)`；ADI TX 取 SC16 的高 12 位，RX 符号扩展后的预期幅值为 `±128`。BRAM 记录从第一对被接收开始，继续采集停止后的 128 个时钟；PS 经 AXI 读取，以太网取回后逐对比较。该重复向量能查出时序缺口、相位、符号和位宽错误；若每四对完整交换且样本值不变，则无法凭该向量区分。

复用第三阶段的 SPI 和 ARM 构建，再执行：

```sh
make -C firmware fpga-tx-loop JOBS=8
cmake --build build/e200-lvds-arm --target e200-lvds-check
tools/e200/run-lvds-check.sh --fixed-iq
```

脚本核对构建哈希、布线后的时序和 TX 引脚绑线，用 FPGA Manager 临时加载；只有读回芯片内部回环已启用、TX LO 已下电、TX1 取桥输入而 TX2 选零后才触发固定 IQ。每档结束读回数字静音与回环关闭，退出时恢复经 SD 只读校验的数字 v4。`artifacts/e200-lvds/fixed-iq.*` 保存板端日志、原始捕获、校验和和主机对比日志。这项检查不接导航 IQ，也不验收模拟传导链路。


2026-11-26 板端结果：两档捕获均通过校验和检查，TX 与 RX1 各 4096 对全部逐样本匹配；DAC 请求和 ADC 有效节拍均为每 4 个 DATA_CLK 一对。记录包括首对 TX 到首对 RX1 的数字回环延迟和最后一个有效回环样本之后的零样本：

| RX/TX 采样率 | 匹配 IQ 对数 | 回环延迟 | RX1 尾端零对数 | 捕获行数 |
| --- | ---: | --- | ---: | ---: |
| 30.72 MS/s | 4096 | 46 DATA_CLK（374.35 ns） | 20 | 8256 |
| 61.44 MS/s | 4096 | 46 DATA_CLK（187.17 ns） | 20 | 8256 |

布局布线报告的最差建立和保持余量分别为 `+0.109/+0.031 ns`；异步 FIFO 指针的两项总线偏斜检查通过。新增跟踪器的 `CDC-6` 涉及独立同步的 `DONE`、溢出、已使能三个标志，PS 在 `DONE` 生效后才读冻结数据；跟踪器无 Critical CDC。布线后确认 `enable`、`txnrx`、`tx_amp_en1` 的驱动均为 GND。

证据：[`host-check.log`](../artifacts/e200-lvds/fixed-iq.VdjOkl/host-check.log)、[`board.log`](../artifacts/e200-lvds/fixed-iq.VdjOkl/board.log)、[`restored.log`](../artifacts/e200-lvds/fixed-iq.VdjOkl/restored.log)。两档结束均读回 BIST 和芯片回环关闭、DAC 全通道选零、TX LO 下电；同次启动恢复数字 v4，回读 `state=IDLE`、`iq=00000000`，临时 SPI 叠加和模块已移除。SD 未写入。模拟射频输出和接收机验收仍待进行。


### 7.68 MS/s 候选时钟（主机计算）

使用导入的 no-OS `ad9361_calculate_rf_clock_chain`，按双向 FIR 旁路、RX/TX 等速、默认速率策略计算，得到 RX/TX 均为 `[983040000, 61440000, 30720000, 15360000, 7680000, 7680000]` Hz。主机证据为 `artifacts/e200-lvds/clock-chain-offline.eUZS0G/result.log`。当前 2R2T LVDS 配置按驱动公式对应 30.72 MHz DATA_CLK。这次只运行计算函数，没有 SPI 或时钟读回。

7.68 MS/s 的单独诊断档已完成主机和 ARM 构建。它复用签核过的固定向量比特流，只在 RAM 中加载，依次验证 ADI 计数器估算的 DATA_CLK（30.72 MHz，容差 1%）、双向 LVDS PN 和 4096 对固定 IQ 芯片内部回环，最后恢复数字 v4。AD9361 初始化包含 TX 校准；应先断开 GPS 模块、将 E200 TX 接到 50 Ω 负载，才能运行此档：

```sh
cmake --build build/e200-lvds-arm --target e200-lvds-check
E200_LVDS_TX_TERMINATED=yes tools/e200/run-lvds-check.sh --7m68
```

`E200_LVDS_TX_TERMINATED` 记录操作员对物理接线的确认：脚本不能检测负载。开始测试向量前会关断 TX LO 并从芯片读回其状态。当前未上板运行，构建证据在 `artifacts/e200-lvds/7m68-preflight.ajp8kmp4/`。

该速率若通过实测，导航 IQ 可按同一数据率接入；连续运行仍需由 DAC 的样本消费节拍约束生产端。若该速率未通过，保留已验证的 30.72/61.44 MS/s 接口，单独验证 4×/8× 插值及跨时钟节拍。

导航 IQ 连续流的外部节拍、EOS 和会话控制联合仿真已通过，导航候选位流与 PS 入口已生成；接入边界和实机未完成项见 [导航 TX 数据路径](e200-navigation-tx.md)。当前板级固件仍为数字 v4。
