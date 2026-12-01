# 导航 IQ 到 AD9361 的连续数据路径

2026-11-27，E200 完成 7.68 MS/s 固定 IQ 和导航 IQ 的 AD9361 数字回环，并在 TX 接 50 Ω 负载的条件下跑完 49 秒八星 GPS 场景。SMA 端仪表测量和 E316 实机定位待完成。旧数字 v4 固件的默认采样节拍为 FCLK0=100 MHz 下的 48/625。

## 数据与节拍

```mermaid
flowchart LR
    PS[PS GPS1 参数和符号事件] --> GEN[八星定点 IQ 生成器]
    GEN -->|SC16 Q:I| FIFO[XPM 异步 IQ FIFO]
    FIFO -->|DAC 请求| DAC[AD9361 TX 输入]
    FIFO -->|写域容量预留| CE[采样使能 至少间隔4拍]
    CE --> GEN
```

生成器的 `EXTERNAL_PACING=1` 档每接受一次同步的 `i_sample_ce`，推进一个信号样本；暂停不推进载波、码相位、帧内偏移和符号事件。现有相位反馈需要至少 4 个 FCLK0 时钟的使能间隔。输入在 E0 接收，IQ 与样本号在 E5 后同时可见；异步 FIFO 在 E6 写入。`gnss_sample_pacer` 保证最短间隔，允许容量反馈延长间隔。

DAC 桥原来的 `o_wr_ready` 仍对实际到达的 IQ 提供写入许可。新增 `o_wr_issue_ready` 使用写域 FIFO 计数：不足 48 对且已退出复位时才允许生成器再发出一个样本。这为流水中的 IQ 留出余量，接口允许最多 8 对尚未到达 FIFO 的样本；当前生成器与 pacer 的组合最多约 2 对。写域读指针同步造成的滞后会提前限流。DAC 继续使用原来的成对 I/Q 请求、预填充和故障静音契约。

外部节拍只决定计算发生的时刻，物理样本率由 DAC 消费决定。信号参数仍按 7.68 MS/s 计算，因此实机必须把 AD9361 配成该样本率；仿真中故意改变 DAC 时钟仅用于检查流控，不证明这些失配时钟下的 GPS 频率正确。

板级候选 `v4-nav-loop` 把生成器、节拍器、会话控制和 DAC 桥放在 BD 外；BD 只提供 ADI、AXI GPIO 和基础设施。下面记录完成/排空、看门狗与 PS 顺序。候选不会自动装入 E200。不能直接用 `o_wr_ready` 取代预留容量的生成许可，也不能把数字 v4 的自由运行 IQ 直接接到 FIFO。

## 可重复验证

```sh
make -C firmware fpga-v4-cosim
make -C firmware fpga-v4-paced-cosim
make -C firmware fpga-nav-dac-sim \
  NAV_GPS1_TRACE=/home/wcc/vm_box/gps_sim/artifacts/e200-ps-pl/v4-dma/run.VR8heN/frames.gps1
```

`NAV_GPS1_TRACE` 指定实际 PS 提交的 GPS1 流，其第一帧必须从样本 0 开始、采样率为 7.68 MS/s。测试截取首帧前 32,768 对和对应符号事件，重新计算 CRC，并由 C 参考模型渲染期望 IQ。原始帧、截取帧与参考 IQ 的哈希写入 `build/e200-nav-dac-paced/vectors.json`，没有把截取场景当成完整导航验收。

验证结果：

- 默认节拍：邮箱拒绝/清空、单/双/四/八星各 729,600 对、双星饱和及八星 6,182,400 对供帧回归通过。
- 外部节拍：使能间隔在 4/5/7/13/14/101 个时钟间变化；单/双/四/八星各 729,600 对 IQ 和样本号与 PS 逐样本一致，双星饱和与邮箱故障回归通过。证据在 `build/e200-gnss-v4-paced/{target-regression.log,default-regression.log}`。
- XSim 联合：实际 XPM FIFO，DATA_CLK 半周期分别为 15 ns、17.5 ns、16.276 ns，每 4 拍消费一对；两段各 32,768 对完整消费、一段在 1,000 对时停止。生成端和 DAC 端均与 PS 参考相同；停止、复位、重启通过。
- 对照：把同一测试的生成器改回自由运行，在第 116 对出现 FIFO 欠载。正反对照见 `build/e200-nav-dac-paced/{simulation.log,negative.log,target-check.log}`。
- 桥的原 ADI TX 子核仿真、固定向量台架仿真和桥的 Zynq-7020 独立综合仍通过，分别见同目录的 `ad9361-dac-bridge-sim.log`、`fpga-tx-bench-sim.log`、`ad9361-dac-bridge-synth.log`。

测试也覆盖了一个新复现的问题：外部节拍较快时，状态进入 DONE/FAULT 后仍有已发出的尾部 IQ 在流水中。现在这些尾部数据照常写出，但不会重新污染已清零的“最后 IQ”诊断值。默认节拍回归已同时核对。

上述证据不覆盖板级布局布线、外部 LVDS 时序、7.68 MS/s 芯片回环、模拟发射、输入功率和 E316 实际定位。

## 导航会话与正常排空

`gnss_stream_v4.o_last` 只与最终 IQ 的 `o_valid/o_sample` 同拍成立；最终帧成功提交时记录 `end_sample-1`，由已对齐的输出样本号识别最后一对。`o_idle/o_fault/o_clear` 供外层管理会话，不改变 A3 邮箱 ABI。源的 DONE 可能早于最后一对 IQ 通过 FIFO，不能据此立即清空。

`gnss_dac_bridge.WITH_LAST=1` 使用 33 位 `{last,Q,I}` FIFO，EOS 和 IQ 原子跨域；消费最后一对的沿后锁定静音并保持 DONE。默认 `WITH_LAST=0` 保留旧 32 位桥行为。当前仍要求至少 8 对以上预填，PS 导航入口要求场景至少 16 对。

`e200_nav_tx` 的 FCLK0 看门狗观察“每消费 128 对翻转”的进度位，持续播放会刷新它，因此不会把长会话当成超时。默认 `2^24/100 MHz`，约 168 ms 无进展后终止；DAC 停钟时由 FCLK 寄存器断言桥复位，应用 IQ 不依赖 DAC 时钟归零。已进入 ADI 内部流水的样本不能被此机制撤销；模拟残留与 LO 另行验收。

启动要求先 TX disarm、源 CLEAR/IDLE，并观察 DAC 域旧活动/完成/故障标志清除，再宣告 READY。中途撤销、源 CLEAR/FAULT、写侧超量、DAC 故障或超时均锁定退出；旧源队列不能通过再次拉高 ARM 恢复。正常 DONE 保留至显式 disarm/CLEAR。没有先建立 TX 会话的旧 PS 程序只能让源等待，不会自行输出导航 IQ。

候选复用 `0x43c60000` 的命令位 0，状态在 `+8`。状态高 16 位为 `0x4e54`；低位如下：

| 位 | 含义 |
| --- | --- |
| 0 | ARM 回读 |
| 1 | DAC ACTIVE（经过 CDC） |
| 2 | DAC 完整消费 EOS，正常 DONE |
| 3 | 会话 FAULT |
| 4 | 欠载原因锁存 |
| 5 | 无进展超时原因锁存 |
| 6 | 可接受新会话 READY |
| 7 / 8 / 9 | 源故障 / 写侧超量 / 中止原因锁存 |

`v4-nav-loop` 的 shell ID 为 `0x474e0002`，与旧 `0x474e0001` 区分；保留 TX/RX 数字 trace 地址。`enable/txnrx/tx_amp_en1` 仍固定接 GND。应用层数字静音和这些管脚状态不构成 RF 输出功率证明。

## PS 导航入口和构建

```sh
make ps-arm-static
make -C firmware fpga-nav-tx \
  NAV_GPS1_TRACE=/home/wcc/vm_box/gps_sim/artifacts/e200-ps-pl/v4-dma/run.VR8heN/frames.gps1
make -C firmware nav-tx-overlay
```

`gnss-ps run-scene-v4-nav RINEX CONFIG`：先通过常驻 GPIO 核对导航 shell ID，再打开并独占 `gnss-nav-tx` UIO。专用 overlay 为 `firmware/board/e200/linux/gnss-nav-tx-overlay.dts`，只有核对对应 bitstream 后才可加载，不能靠 overlay 的存在推断 PL 地址存在。入口不初始化 AD9361、不设置 LO、不选择 ADI 数据源；这些仍需先完成目标采样率的芯片数字回环。

顺序为 TX disarm → 源 CLEAR → PS 预填 → 等待 READY → TX ARM 并确认接受 → 源 ARM → 续帧与故障检查 → 源 DONE → 等 DAC DONE → disarm → CLEAR。故障退出先 disarm 再 CLEAR。Mailbox 与 DAC 状态不是原子快照，不用一次 RUN/DONE 过渡差异判失败；最终检查总样本数、帧数及 DAC EOS 完成。

主机 `e200-nav-protocol` 测试覆盖 profile 拒收、READY/ARM、等待排空不提前清理、超时、时钟错误、中断和故障时 disarm。主机 CTest 17/17 通过；ARM 静态程序已构建。在 E200 数字 v4 上实测该新入口按预期返回“requires shell 0x474e0002”，在访问可选 AXI 从设备前拒绝启动；未初始化 AD9361，boot ID 不变、FPGA Manager 仍 operating、DT AD9361 仍 disabled。证据：`artifacts/e200-nav-tx-profile-guard.AkOMUw/board.log`。这只证明版本保护与程序可运行，尚未执行板端导航会话。

`make -C firmware fpga-nav-session-sim` 使用上述 PS 帧派生向量，覆盖完整 IQ/EOS、持续时间超过测试看门狗周期的正常运行、中途停止、活动 CLEAR、无末帧的源停供、不配对请求、DAC 停钟、旧 DONE 滞留、错误 ARM 顺序与恢复。证据在 `build/e200-nav-dac-paced/{session-simulation.log,session-extended-check.log}`。测试包含真实 XPM FIFO；不覆盖外部 LVDS 和模拟链路。

## 候选实现结果与边界

`build/e200-nav-tx-loop/` 已导出位流与 XSA，`SHA256SUMS` 校验通过；`navigation-candidate.json` 记录主要源码、ARM 程序、overlay 和硬件产物的哈希。

- Vivado 2022.2、`xc7z020clg400-2`，现有约束下 WNS `+0.013 ns`、WHS `+0.051 ns`，FCLK0 建立余量 `+0.036 ns`；余量较小，不推断额外 Fmax。
- 24,515 LUT（46.08%）、31,048 FF（29.18%）、54.5 BRAM（38.93%）、30 DSP（13.64%）。包含诊断 trace 资源。
- FIFO 三项总线偏斜通过。`u_nav_tx/u_stream` 没有 Critical CDC；全局 11 条 Critical 路径与原固定 IQ 台架相同，均位于 RGMII/PS 基础设施，未把它们标记为消除。XPM 独立状态位组仍有 CDC-6 提示；ADI 和 trace 的既有提示仍保留，详见 `cdc.rpt`、`cdc-review.json`。
- 三个 TX 控制管脚在布线后均为 GND 驱动。DRC 无 Error，保留工具警告；外部 LVDS 输入/输出延迟尚未签核，因此“现有约束满足”不能替代板级时序验收。

板上试验结果见下文。剩余验收为仪表端功率和频谱测量，以及校准后的 GPS 传导测试。


## 完整短导航 trace（2026-11-27）

`gnss-ps run-scene-v4-nav-trace RINEX CONFIG FRAMES.gps1` 保存同次实际提交并收到确认的 GPS1 参数帧。需要同时捕获 DAC/ADC trace 时，使用 `run-scene-v4-nav-capture RINEX CONFIG FRAMES.gps1 IQ.trace`；该入口只接受 `duration_ms=1`，两个文件均用独占创建，已有证据不会被覆盖。

捕获入口在导航 shell 保护后打开专用 trace UIO，源 ARM 前使能捕获；完成全部导航样本并等待 DAC DONE 后，继续等待 trace DONE、读回完整尾部，随后才 disarm/CLEAR。超时、溢出、错误签名、读回确认错误及中断均失败退出。overlay 现在还暴露 `gnss-nav-trace-control`（`0x43c70000`）和 `gnss-nav-trace-data`（`0x43c80000`）。此入口仍不初始化 AD9361；运行前需要匹配位流和 overlay，并独立完成 7.68 MS/s 的 ADI 时钟、引脚 RX、TX1 bridge、芯片数字回环配置。

主机比较命令：

```sh
python3 tools/e200/check-nav-loop.py IQ.trace FRAMES.gps1 \
  --renderer build/e200-nav-trace-sim/host/gnss-iq-reference \
  --ca-rom build/e200-nav-trace-sim/gps_ca_v3.mem
```

比较器先校验整段 GPS1 的 CRC、帧连续性和样本总数，再用 C 定点模型渲染参考。它逐对比较完整 SC16 TX、ADI 高 12 位并符号扩展后的 RX、请求/有效节拍、EOS 和静音尾部；对整个序列搜索唯一延迟，不把首个非零样本当成导航起点。输出包含 trace、GPS1、码 ROM 和参考 IQ 的 SHA-256。

`make -C firmware fpga-nav-trace-sim NAV_GPS1_TRACE=...` 使用真实 PS 帧派生的 7,680 对测试，实例化生产生成器、会话、XPM FIFO 和完整深度 trace。结果为 15,424 行、零溢出、7,680 对逐样本一致、20 对尾零。RX 是 46 DATA_CLK 周期延迟的数字模型，**不能据此声称 AD9361 实物或 RF 已通过**。证据在 `build/e200-nav-trace-sim/{simulation.log,comparison.json}`。主机协议测试还覆盖导出字节序、等待尾部及溢出/签名/超时/中断/无结束标记失败分支。


## AD9361 导航芯片回环运行器（2026-11-27）

`e200-lvds-check --nav-iq RINEX CONFIG FRAMES.gps1 IQ.trace` 复用 `gnss-e200-runtime` 的场景解析、shell 保护、参数供帧和完整 trace 导出；不通过 shell 拼接调用第二个程序。该入口要求明确的物理端接声明、有效的 1 ms / 7.68 MS/s 场景、不存在的输出文件以及导航 shell `0x474e0002`，以上检查都在 `ad9361_init` 前完成。输出使用独占创建；已有普通文件和符号链接不会被覆盖。

初始化后读回采样率、两路最大 TX 衰减、DATA_CLK，运行 RX PN 与 TX 芯片回环的正/负对照，然后选择 ADC 引脚输入和符号扩展、TX1 bridge、TX2 ZERO、芯片数字回环及 TX LO power-down，并读回相关寄存器。PS 负责会话及 trace；正常/错误返回后运行器选择 DAC ZERO、关闭 BIST/芯片回环并核对 TX LO power-down。初始化过程本身含芯片校准，不能把后续 LO 关闭读回当作初始化全程无 RF 的证明，因此当前 GPS 直连接线尚不满足运行条件。

`tools/e200/run-lvds-check.sh --nav-iq` 已加入候选/软件清单校验、RAM staging、只读 SD 基线位流核对、导航 shell 检查、专用 UIO overlay、同次 GPS1/IQ 回传及主机逐样本比较。板端脚本退出时移除 overlay/SPI 驱动并恢复基线 v4 位流，核对 boot ID 不变；不会写 SD。`scenarios/gps-v4-trace.conf` 为 1 ms 历史数字测试场景，不能用于定位验收。实际操作顺序仍是先完成 `--7m68` 固定 IQ 芯片回环，再运行 `--nav-iq`；物理端接变量必须来自真实状态，不得代替接线检查。

主机 20 项 CTest 通过，覆盖无端接声明、缺输入、错误时长、已有输出/符号链接和错误 shell 的拒收。ARM 静态构建通过。E200 恢复连接后，新 runtime 在旧数字 v4 上完成八星 7,718,400 对、CRC 拒收、断粮、SIGKILL 与恢复检查；新物理/shell 保护也已在该板验证。证据 `artifacts/e200-ps-pl/runtime-library.ozbd5gte/`。这轮未加载导航候选、未执行完整导航运行脚本、未初始化 AD9361，芯片/RF/定位验收仍未完成。


## 导航位流上板缺时钟试验

E200 通过 FPGA Manager 临时加载 `0x474e0002`，GPIO 将 AD9361 RESETB 拉低，SPI 保持未绑定。导航会话控制及两个 trace UIO 设备均成功枚举。第一轮执行 1 ms 场景捕获，未收到 trace ARM 确认，PS 超时并清除源。第二轮运行相同场景且不捕获 trace，导航会话进入 ARM，采样时钟看门狗报告 `0x4e540029`，PS 再次清除源。两次均读到 `IDLE` 且队列为空。

退出后恢复了与 SD 启动文件一致的 v4 基线。读回 shell `0x474e0001`、FPGA Manager `operating`、AD9361 `disabled`，boot ID 相同，三个导航 UIO 节点均已移除。E316 同期 `gpspipe` 读到 `TPV mode=1` 和 `SKY nSat=0/uSat=0`。板端日志和接收记录见 `artifacts/e200-ps-pl/nav-no-clock.l78x3rch/`。


## 50 Ω 端接台架结果（2026-11-27）

固定 IQ 数字回环的 RX/TX PN 检查及负对照均通过，4,096 对 IQ 逐样本一致。八星导航数字回环的 7,680 对 IQ 与同次 PS 参数帧渲染结果一致。两项均测到 46 个 DATA_CLK 周期的延迟和 20 对尾零。证据分别为 `artifacts/e200-lvds/7m68.yNm0Re/host-check.log` 和 `artifacts/e200-lvds/nav-iq.IatD7c/nav-comparison.json`。

GPS L1 的本振回读为 `1575419998 Hz`。驱动将分数分频字取整，再把回读截断到偶数 Hz，复算与板上数值一致。诊断按 L1 配置接受 ±2 Hz 的回读偏差，并继续要求 3 MHz 带宽精确回读及独立的硬件锁定位。

本次脚本使用默认 `scenarios/gps-v4-rf-bench.conf`，播放八星 49 秒，共提交 490 帧。样本计数为 `376320000`，与预期一致，削顶为 0。DAC 报告 `DRAINED`，PS 回到 `IDLE`，随后读回 DAC ZERO、BIST 和芯片回环关闭、TX LO power-down。恢复核对得到 v4 shell `0x474e0001`、FPGA Manager `operating` 和原 boot ID。测试中主机 SSH 轮询有短暂超时，板端会话正常结束，日志和参数帧已回传。证据 `artifacts/e200-lvds/nav-rf.mvI7N5/board.log`、`nav.gps1`、`nav-traces.sha256` 和 `restored-board.log`。

板端日志记录本振锁定、采样计数和退出状态。外接仪表仍需测量 SMA 端频谱、输出功率和停止后的残留，之后再校准至 E316 的传导测试链路。
