# 当前验证矩阵

当前验收对象为 SDR 信号源。接收机配置、定位、TTFF 和接收机 C/N0 验收后置；相关信息缺失不阻塞算法、PS/PL 或 SDR 独立测试。下面“尚未实现”项仍需实际完成，范围调整不会把计划能力变为已验证能力。

| 检查 | 自动入口 | 当前边界 |
| --- | --- | --- |
| 本机工具可执行 | `make check-env` | 不等同 FPGA 功能或工具箱所有 API 验证 |
| 导入源完整性 | `make verify-sources` | 校验项目内文件和来源哈希 |
| 控制库主机/ARM 编译 | `make test`、`make arm` | 不调用硬件初始化；不是 TX 实测 |
| 来源校验错误处理 | CTest project-tools | 修改、丢失、越界路径和外部软链接应失败 |
| GPS 码 | `make matlab` | PRN1–32 完整周期对照，前8 PRN ICD前缀和相关旁瓣 |
| GPS 时间 | `make matlab` | GPST 正负进位/跨周，拒绝非整数周和 NaN；无 UTC/BDT 转换 |
| RINEX2 | `make matlab` | 固定 GPS 文件、多历元、拒绝 NaN版本/不支持版本/截断/无效日期/复数及非法数值语法 |
| 卫星轨道/钟差 | `make matlab` | 96 个独立参考状态、速度有限差分、拒绝跨周伪复用过期星历 |
| 距离和多普勒 | `make matlab` | 光行时、地球自转、钟差符号及退行负多普勒；无大气模型 |
| 短 IQ 数学原语 | `make matlab` | 分块等价、码片精确边界、大样本载波交替、显式分数频率、极性/幅度、缺符号/过期数据/超精度范围拒绝 |
| 广播量化 | `make matlab` | 422 条归档记录，正负/半 LSB/越界、URA 映射、参考历元和保留 IODC 检查；同一回读值供轨道及电文使用 |
| LNAV 字编码/校验 | `make matlab` | 232 个独立 C 向量、手工零载荷向量、四种前字状态、反相/归零及 30 个单比特错误位置 |
| LNAV SF1–3 | `make matlab` | 独立字段布局、HOW 指向下一子帧、传输周/周边界、连续校验、显式状态及 fit/AODO；只有 18 秒子帧片段 |
| LNAV 页面/整帧/位流 | `make matlab` | 表20-V页ID、dummy交替数据、50个独立C子帧字链、MSB顺序、26帧与25页/跨周/分块一致；正文为合成测试数据 |
| 信号时间查询 | `make matlab` | `range_model.signal_time`直接输入，导航位/码周期/码相位同源；严格起止覆盖和一ULP边界 |
| PS C SEM/语义页 | `make test`、`make arm`、`make matlab` | 严格本地文件、完整/模周与年龄、健康映射/配置、输出原子性；105页/65条回读对照，ARM只编译未运行 |
| PS C完整导航/传播 | `make test`、`make arm`、`make matlab` | 50页面和5350个字、422条RINEX/回读、96状态/32传播组；文件标签/前缀及跨周终点回归 |
| PS固定多星参数/事件 | `make test`、`make matlab` | 30分钟18000个100ms历元；3场景1656通道历元和1224符号事件独立对照；100MHz跨周边界 |
| PS 定点/参数帧/消费队列 | `make test`、`make arm` | Python 字节/整数对照；4–100 MHz 数值范围、8星场景入队、连续相位、错误拒收和故障静音参数；无硬件消费 |
| PS 软件补帧与正常结束 | `make test`、`make ps-verify` | 短场景实跑软件队列并检查重试；主机 30 分钟逐帧解码和覆盖检查 |
| GPS 单星／多星数字 IQ | `make -C firmware fpga-v4-cosim` | 1/2/4/8 星与定点参考逐样本一致；覆盖 CRC/语义错误、背压、欠载、削顶；不覆盖插值和 DAC |
| 双星／八星接收机离线回放 | `artifacts/e200-ps-pl/v4/run_receiver.sh` | 49 秒初版 RTL 捕获，最终 RTL 已核对短前缀；跟踪／LNAV／星历对照及八星离线位置解，不是 RF 验收 |
| E200 v4 SD 启动与板上补帧 | `artifacts/e200-ps-pl/v4-board/` | SSH、哈希、`0xA3`、2/4/8 星各 10.005 秒；写卡前八星 60.005 秒。AD9361 禁用 |
| E200 八星数字长测 | `artifacts/e200-ps-pl/v4-endurance/result.log` | 1800.27 秒；18,000 帧、13,824,000,000 样本、零削顶；同次启动，AD9361 禁用 |
| E200 v4 诊断与异常恢复 | `artifacts/e200-ps-pl/v4-closeout/board-check.log` | 静态场景、有效 IQ 回读、CRC 首帧拒收并重试、停供与 SIGKILL 在 4,608,000 样本进入 FAULT、终态零 IQ、CLEAR 和新会话 |
| E200 v4 混合三类负载 | `artifacts/e200-ps-pl/v4-closeout/mixed-short.log` | 10.005 秒、101 帧、76,838,400 样本、零削顶；排空前最低 2 帧；单帧 p99.9 桶上界 49 ms，未达到 <20 ms 目标；30 分钟正在运行 |
| v4 通用包 | `make -C firmware sd-v4-image` | 匹配原版 PS 和 v4 XSA/bit 哈希，拒绝台架 SSH 凭据；整卡 FAT32 文件读回；未在台架重写或启动这份通用包 |
| v4 标签 IQ | `make -C firmware fpga-v4-iq`、`tools/e200/check-v4-iq.py` | ILA 候选布线完成、FCLK0 WNS +0.045 ns、WHS +0.007 ns，主机比较器回归通过；E200 JTAG 未接入，板端采集待验收 |
| E200 v4 DMA 数字 IQ | `tools/e200/run-iq-dma.sh`、`docs/e200-iq-dma.md` | 板端 200 ms ramp 与 GPS 八星各 1,536,000 对；GPS 与同次提交帧的主机定点回放逐样本一致；无输入超时不交付样本，随后抓取恢复；恢复原 v4、SD 哈希不变 |
| E200 FPGA 分层 | `make -C firmware fpga-sim fpga-v3-sim fpga-v4-cosim fpga-v4-dma-sim` | GPS1 从生成 wrapper 的外层例化；新旧 v4/v4-dma 硬件交接地址一致，DMA 配置一致；本轮未上板 |
| AD9361 数字 TX 输入 | `make -C firmware ad9361-tx-sim` | XSim 验证 ADI 核的 SC16 高 12 位、I/Q 通道及请求、ZERO 选择；欠载状态不会自动静音。CDC、外部 I/O、芯片和 RF 均未验收 |
| AD9361 DAC 输入桥 | `make -C firmware ad9361-dac-bridge-sim ad9361-dac-bridge-synth` | 固定向量跨时钟逐对送入 ADI TX 子核；验证停止、欠载和异常后的数字静音及复位恢复；Zynq-7020 独立综合通过，未接板级顶层 |
| E200 TX 台架控制 | `make -C firmware fpga-tx-bench-sim`、`artifacts/e200-tx-bench/xsim-production/simulation.log` | 短脉冲、撤销、链路故障及 DAC 停钟超时回归通过；另验证默认完整 4096 对顺序和终态归零；板端固定 IQ 另见下项 |
| E200 TX 台架布线 | `build/e200-tx-bench-fixed/timing.rpt`、`cdc.rpt`、`bus-skew.rpt` | 已导出 XSA/LTX，既有约束下建立/保持余量 +0.082/+0.011 ns；新增复位路径无 Critical，XPM FIFO 总线偏斜通过；外部 LVDS 延迟未签核 |
| E200 台架 SPI | `make -C firmware tx-bench-spi`、`artifacts/e200-lvds/spi/board-mode1.log` | ARM 模块和 40 个符号 CRC 通过；旧 `0xff` 用 RESETB 和 SPI Mode 1 解决，三次读回产品 ID `0x0a` |
| E200 AD9361 双向 LVDS | `tools/e200/run-lvds-check.sh`、`docs/e200-ad9361-handoff.md` | 原 v4 和 TX 台架候选均通过 30.72/61.44 MS/s 的 RX PRBS、TX 芯片回环；每方向 1 秒，四路 I/Q 无 PN 错误，切掉测试源后均报错。恢复原 v4，未写 SD；不覆盖固定 IQ 或模拟 RF |
| E200 DAC 桥与 AD9361 固定 IQ 数字回环 | `tools/e200/run-lvds-check.sh --fixed-iq`、`artifacts/e200-lvds/fixed-iq.VdjOkl/host-check.log` | 30.72/61.44 MS/s 各 4096 对 TX 与 RX1 匹配；每 4 个 DATA_CLK 一对，延迟 46 个时钟，各 20 对尾零；恢复 v4 IDLE，未写 SD、未验收模拟 RF |
| 导航 IQ 外部节拍与 DAC FIFO | `make -C firmware fpga-v4-paced-cosim`、`fpga-nav-dac-sim` | 单/双/四/八星逐样本及实际 XPM FIFO 三种时钟比例通过；自由运行对照在第 116 对欠载；已接导航候选顶层、尚未加载，详见 `docs/e200-navigation-tx.md` |
| 导航 TX 会话与 EOS | `make -C firmware fpga-nav-session-sim` | PS 逐样本 IQ、FIFO EOS 正常排空、活动 CLEAR、停供、停止/停钟/异常与重启仿真通过；候选位流已完成，WNS/WHS +0.013/+0.051 ns，无新增导航 Critical CDC；未加载或发射 |
| PS 导航 TX 生命周期 | `e200-nav-protocol`、`gnss-ps run-scene-v4-nav` | 主机 CTest 17/17，ARM 静态构建通过；只在导航 shell 及专用 UIO 上启动，等待 DAC DONE 后 CLEAR；在数字 v4 上按预期拒绝错误 profile，板端导航会话未运行 |
| AD9361 7.68 MS/s 候选时钟与数字回环 | `tools/e200/run-lvds-check.sh --7m68`、`docs/e200-ad9361-handoff.md` | 本地 no-OS 时钟计算同时返回 RX/TX 7.68 MS/s，主机与 ARM 诊断已构建；待断开 GPS 并将 TX 接入 50 Ω 负载后上板验证 |
| E316 GPS 实机定位 | `docs/e316-gps-acceptance.md`、`tools/e316/check-gps-fix.py` | 用户确认 SMA 直连，偏置、隔直和输入功率未实测；八星 IQ 与高 12 位量化后离线均解得 0.574 m 三维偏差；实际无定位基线被检查器拒绝；模拟传导和模块定位尚未验收 |
| v4 → v2 SD 回退 | `tools/e200/rehearse-v4-sd-rollback.sh` | 实际台架打包输入、FAT32 文件副本内更新与回退后逐字节相同；板上未重启 |
| BDS MATLAB 原语 | `make matlab-bds` | 名义 BDT、全部 63 PRN 码周期对比 GNSS-SDR；2048 种 BCH 输入、D1 首字/交织/NH；不覆盖 D1 字段和整机 |
| AD9361 TX、BDS、联合、校准和产测 | 尚未验收 | 模拟 RF、B1I/D1、双系统、功率校准与产测闭环待验收 |

独立参考采用同样的广播轨道方程并共享同一星历输入；极小的数值差异证明实现一致，不证明物理模型没有共同缺项。传播模型与参考工具近似方式不同，因此使用可解析圆轨道案例独立核对光行时和地球自转符号，不将两者距离差异混作精度提升。

SDR 后续验收依次覆盖：电文独立逐位对照、定点/RTL 逐样本一致、板端 PS 参数耗时和队列状态、AD9361 接口校准、频谱/IQ 捕获、连续输出及注入故障后的静音。外部频谱/IQ 测量不能单独证明导航电文正确，数字协议对照也不能替代真实 TX 连续性；两类证据分别保存。

语义页新增回归（`make matlab`）：32个历书+3个UTC/健康C参考页、4种字面布局；RINEX头字段、缺失/重复、整数字段/范围、8/6位健康一致、共同历书周/toa、缺失SV63、整个页面6秒有效期与8位周歧义。有效期来自显式声明，不证明物理数据新鲜度。
