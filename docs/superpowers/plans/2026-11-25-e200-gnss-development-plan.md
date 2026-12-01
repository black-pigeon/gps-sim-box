# E200 GPS／北斗模拟器开发计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Use superpowers:subagent-driven-development only when the user authorizes delegation. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 E200 上完成 PS 自主计算、PL 连续生成的 GPS L1 C/A＋北斗 B1I/D1 产线测试源，提供可重现的场景、射频校准和自动判定。

**Architecture:** PS/Linux 运行场景、轨道、导航电文和参数调度，PL 负责码／载波相位、符号调制、多星求和及插值频移，AD9361 TX1 输出复合信号。先验证 GPS，再验证 BDS D1，最后联合运行；MATLAB 是数值基准，离线向量用于回归，不替代板端实时计算。

**Tech Stack:** Zynq-7020、E200、ADI no-OS、C11、CMake/CTest、Verilog/SystemVerilog、Vivado/Vitis 2022.2、Icarus/Verilator/XSim、MATLAB R2020b、Python 3、现有锁版本 Linux/Buildroot 工具链。

**Spec:** `../specs/2026-11-25-e200-gnss-design.md`。2026-11-25 用户已授权实施，确认 E200＋AD9361 和 MAX-M8Q。2026-11-26 实施状态见[计划与设计对照](../../progress.md#开发计划与设计对照2026-11-26)及[验证矩阵](../../verification-matrix.md)：GPS 1–8 星数字链路已上板，完整 RF、北斗和产测里程碑仍待完成。下面各任务保留原始完整验收要求。

## 当前执行范围：优先完成 SDR 信号源

2026-11-25 用户明确先专注 SDR 实现。MAX-M8Q 接入、接收机配置、冷启动、TTFF、定位误差和接收机 C/N0 判定全部后置；相关资料保留，不作为当前开发或 SDR 阶段验收的前置条件。

先完成 GPS 纵向链路，再扩展北斗。T04/T05 先实现 GPS 所需子集，不等待整个双系统 M1 完成才开始 GPS RTL；支持北斗时补齐对应数值与接口验证。完整任务原有的接收机验收保留为后续项，不将 SDR 子集通过误记为完整里程碑通过。

| 顺序 | 当前工作 | SDR 侧验收证据 |
| --- | --- | --- |
| 1 | T02 GPS 广播量化、LNAV、场景参考 | 独立电文逐位对照、广播回读与轨道同源、码/符号/时间一致 |
| 2 | T04/T05 GPS 定点、PS 场景库与参数协议 | 数值/滤波预算、主机/ARM 对照、参数时标和错误注入 |
| 3 | T06/T07 单星→8 星 PL | RTL 与定点模型逐样本一致、相位连续、队列/欠载/削顶可观测 |
| 4 | T08/T09-SDR E200 集成与自主输出 | 接口校准、TX 连续性、频谱/IQ 捕获、PS 耗时、故障静音与持续运行记录 |
| 5 | T03/T10/T11 的 SDR 子集 | BDS 电文/NH/时间对照、双系统生成及频谱/时序证据 |

SDR 上板仍需确认 E200 自身的 PCB、时钟、TX 路由及测量链路；这些要求与被测模块是否到位无关。

## Global Constraints

- 正式项目根目录已由用户指定为 `/home/wcc/vm_box/gps_sim`；本文下文代码路径均相对该目录。路径表是完整目标结构，实现状态以任务勾选和进度记录为准。
- `/home/wcc/vm_box/fpv_capture` 仅作只读参考；不覆盖它的 FPGA、固件、应用或已有工件，不在其中新增 GNSS 业务实现。
- 首版 E200、GPS L1 C/A 最多 8 星、BDS B1I/D1 最多 8 星；总通道目标 16。待测模块兼容性留到后续接收机验收。GEO/D2、B1C、多频、高动态、RTK、绝对授时后续另列。
- 先导入最小板级接口与控制依赖，再建设独立 GNSS 顶层；不将新业务叠加到当前接近满载的 FPV 工程。
- MATLAB 路径固定为 `/opt/Polyspace/R2020b/bin/matlab`。算法模型基础功能必须可运行，可选工具箱不得成为未检测的隐式依赖。
- AD9361 控制沿用 Linux 用户态 no-OS＋spidev/GPIO 的单一所有者方式；不同时启用 IIO/另一进程争用。引用有权使用的源代码时保留来源、哈希及原许可。
- 参数生效由 PL 输出样本序号决定；Linux 时钟和线程唤醒不能充当信号时间基准。
- 所有关键欠载、晚帧、FIFO 溢出和失锁都要可观测并使本次产测无效，不能只记录日志后继续报 PASS。
- 保留数字与模拟链路的延迟、功率和滤波元数据；首版不宣称可校准 C/N0 或计量级灵敏度。
- 代码改动前按适用技能执行 RTL 规范和测试工作流；用户已授权软件和模型实施。本轮未执行板卡下载、JTAG 或射频发射。

## 一、阶段与完成标志

| 阶段 | 任务 | 必须得到的结果 | 下一阶段前的闸门 |
| --- | --- | --- | --- |
| M0 基线 | T01 | 目标板／模块信息、独立工程、冻结接口 | 范围与硬件配置明确 |
| M1 算法与协议 | T02–T05 | MATLAB 双系统参考、PS/PL ABI、位精确模型 | PRN、电文、时间、数值闭环 |
| M2 GPS PL | T06–T07 | 单星及 8 星 GPS，故障可检测 | RTL 与定点参考一致 |
| M3 GPS 上板 | T08–T09 | 连续 TX 和 PS 自主 GPS 定位 | 单系统真机记录通过 |
| M4 双系统 | T10–T11 | BDS-only、GPS-only、联合定位 | 分系统证据完整 |
| M5 产测化 | T12–T13 | 功率校准、自动判定、可重建固件 | 持续运行及回归通过 |

最早的可演示结果是 M3 GPS 自主定位；首版交付是 M5，不把 M3 冒充完整双系统产测仪。

## 二、接口与目录预分配

| 文件组 | 职责 |
| --- | --- |
| `core/include/gnss_scene.h`、`core/src/{time,rinex,orbit,range,scene}.c` | 场景及观测量计算，无硬件依赖 |
| `core/src/{gps_lnav,bds_d1}.c` | 两类广播电文，输入同一规范化星历 |
| `include/gnss_wire.h`、`core/src/wire.c` | PS/PL 帧显式小端编码、校验与解码 |
| `app/{main,scheduler,pl_device,radio_tx}.c` | CLI、参数预取、PL 访问和射频控制 |
| `app/radio_vendor/` | 从参考工程导入的最小 no-OS 及平台依赖 |
| `fpga/rtl/{gnss_regs,gnss_epoch_queue,gnss_timebase}.sv` | 寄存器、完整帧队列、统一采样时间 |
| `fpga/rtl/{gnss_channel,gnss_prn,gnss_symbol_queue}.sv` | 每星状态、码序列、带时标符号 |
| `fpga/rtl/{gnss_channel_bank,gnss_sum,gnss_interpolator,gnss_mixer}.sv` | 并发通道、位宽增长、插值与频移 |
| `fpga/rtl/{gnss_tx_bridge,gnss_watchdog}.sv` | TX 采样消费、静音、故障锁存 |
| `fpga/board/e200/` | 独立顶层、BD、引脚和最小 AD9361 校准路径 |
| `matlab/{+gnss,tests,run_all.m,export_vectors.m}` | 浮点／定点算法与批量测试 |
| `tests/{core,rtl,crossmodel,system}/` | 独立向量、RTL、跨模型及真机测试 |

关键接口（T01/T05 冻结编码和精度；下面是职责约定）：

```c
int gnss_scene_load(const char *path, struct gnss_scene **out);
int gnss_scene_epoch(const struct gnss_scene *scene,
                     uint64_t output_sample, struct gnss_epoch *out);
void gnss_scene_free(struct gnss_scene *scene);
int gnss_wire_encode(const struct gnss_epoch *epoch,
                     uint8_t *dst, size_t cap, size_t *used);
int gnss_pl_submit(struct gnss_pl *pl,
                   const uint8_t *frame, size_t bytes);
int gnss_pl_status(struct gnss_pl *pl, struct gnss_status *out);
int gnss_radio_open(const struct gnss_radio_config *cfg,
                    struct gnss_radio **out);
int gnss_radio_mute(struct gnss_radio *radio);
void gnss_radio_close(struct gnss_radio *radio);
```

`struct gnss_epoch` 是完整时刻的逻辑快照，不是直接跨 AXI 复制的内存布局。负返回值为明确的参数、超时、容量、版本或硬件错误，不能只返回模糊的“失败”。寄存器读写由内核设备/UIO 映射负责顺序保证与一致快照；生产服务不直接用普通指针写 `/dev/mem`。

以下命令是计划完成后要提供的验收入口，不表示当前目录已经实现这些目标。每项任务先增加对应测试或 testbench，确认能暴露错误，再实现该项；通过后保存证据并形成独立提交。硬件实验是单独门槛，不被软件测试替代。

## 三、任务清单

### T01：冻结硬件、范围和可复用基线

**新增：** `docs/{requirements,reference-audit,ps-pl-abi,verification-matrix}.md`、`reference/source-manifest.json`、`CMakeLists.txt`、`Makefile`、`.gitignore`。
**输入：** 用户实物信息与参考目录；**输出：** 独立工程、完整依赖清单及 M0 决策表。

- [ ] 记录 E200 硬件版本、射频芯片丝印、参考频率、TX1 接口路由、放大／开关控制极性。原理图不明的 TX 路由由隔离台架验证，不用 RX 真值表推断。
- [ ] 后置：记录待测模块型号、D1 支持和冷启动命令；不阻塞当前 SDR 开发。
- [x] 对参考路径、Git HEAD、忽略文件 SHA256 和依赖许可证作清单。特别标识当前顶层 TX 零数据、FIFO 错误不可见、旧 PLL 辅助逻辑和 ADI DAC 校准依赖。
- [x] 创建独立工程，仅导入构建本任务所需文件。保留可配置的板级 RF 参数，不复制四路视频、频谱、采集及 FPV Web 服务。
- [ ] 冻结输出参考面、通道数、采样率候选、LO、内部定点格式、MMIO 地址和版本策略；寄存器地址先与 AD9361/PS 现有映射交叉检查。候选方案不满足实物带宽时在此重选。
- [ ] 后置：确立独立产测指标表。建议名义功率约 −130 dBm/星、正常/衰减 10 dB 两档、静态位置误差目标 10 m、冷启动观察窗 120 s；这些是待测模块确认后的项目目标，不是当前能力或统一行业标准。弱档阈值由合格样机数据确定，不阻塞当前 SDR 算法/固件开发。
- [x] 建立构建入口和依赖自检，运行 `make check-env`；先验证 MATLAB、编译器、仿真器、Vivado 及许可证，再记录版本。目录存在不等于工具完成实际测试。

2026-11-25：芯片 AD9361、DUT MAX-M8Q 已由用户确认；PCB/时钟/TX 路由及实际接收机配置仍待实物核对，不将首个复合条目勾为完成。主机/ARM 控制库和来源校验已运行，尚无完整 FPGA/固件构建。

**验收：** 完整 M0 仍需表格冻结、实装芯片/模块支持明确、参考清单完备、空项目可在主机构建。当前先执行 SDR 子集：可继续模型、C、RTL 和综合；E200 链路关键未知项解决前不冻结 RF 参数或安排完整上板发射。DUT 未到位不阻塞 SDR 子集验收。

### T02：MATLAB GPS 浮点参考模型

2026-11-25 部分实现：已固定历史星历与独立参考、完成 C/A、GPST、RINEX2、轨道/钟差、真空传播、短段单星 IQ、广播量化及 LNAV SF1–3。下面复合条目仍包含完整电文/场景和频谱验证，未满足全部条件，保留未勾选。

本次增量单列，避免误记 T02 完成：

- [x] 广播量化/物理回读及逐字段元数据；422 条归档星历回归。
- [x] LNAV 字编码/校验、前字状态和数据反相；232 个独立向量与错误注入。
- [x] 连续 SF1–3、HOW/周边界、明确 fit/AODO；独立字段布局和 CEI 非法组合回归。
- [x] SF4/5页面结构验证和dummy历书页；显式页面的五子帧整帧、位流序列化、25页循环和跨周。
- [x] 按卫星信号时间查询导航位、码周期和码相位；排他结束及浮点边界回归。
- [x] 显式SF4/5历书/电离层/UTC/健康配置正文生成与有效期；直接复用固定multi-sdr-gps-sim C电文作对照。
- [x] 严格SEM历书读取、PS C语义页库及主机/ARM构建；固定归档来源，105页和65条量化回读通过独立MATLAB对照。
- [x] 显式补齐SF4模拟页策略、PS C完整帧/位流、固定多星参数和逐星符号事件；3场景独立MATLAB对照。
- [ ] 将时变参数/符号事件接入连续多星IQ，完成高采样/滤波和定点误差比较。

**新增：** `matlab/+gnss/{read_rinex_nav,gps_time,sat_state,range_model,gps_ca,gps_lnav,synth_float}.m`、`matlab/tests/test_gps.m`、`matlab/run_all.m`、`scenarios/gps_static.json`。
**输入：** 规范化星历、位置和指定历元；**输出：** 卫星状态、时延、多普勒、电文、IQ 真值和元数据。

- [ ] 固定有权使用的 GPS 星历文件和 SHA256、有效时段及参考位置，解析广播字段并按播发精度规范化；用同一星历计算轨道和生成电文。
- [ ] 用 ICD 向量校验 C/A PRN、GPS LNAV 字校验及跨字状态；覆盖电文符号极性、周边界、子帧／帧转换与任意时刻起播。
- [ ] 实现卫星位置／速度／钟差、发射时刻迭代、地球自转修正、距离和距离率。电离层／对流层模型在场景中显式开关，参考工具必须设为相同模式。
- [ ] 生成独立的高采样浮点参考和候选内部采样波形，检查相关峰、镜像及载波／码多普勒符号。
- [ ] 先生成 1–100 ms 短向量与完整导航比特流；长场景使用分块、保持相位，避免一次在内存中创建数十 GB IQ。
- [ ] 与固定版本 GPS-SDR-SIM 或第二独立实现交叉比对；因模型项不同的差异先统一参数，不能直接增加容差掩盖问题。

**运行：**

```sh
/opt/Polyspace/R2020b/bin/matlab -batch "addpath('matlab'); run_all('gps')"
```

**验收：** 所选 PRN 一整码周期逐 chip 一致；导航数据位和校验逐位一致；同一物理假设下卫星位置与独立参考差异目标 ≤0.1 m、多普勒 ≤0.1 Hz。误差超限时记录原因并修正，不能仅凭相关峰存在通过。

### T03：MATLAB 北斗 B1I/D1 及双系统时间

**新增：** `matlab/+gnss/{bds_time,bds_b1i,bds_d1,bds_nh,bds_sat_state}.m`、`matlab/tests/test_bds.m`、`scenarios/{bds_d1_static,dual_static}.json`。
**输入：** MEO/IGSO 星历和 T02 时间模型；**输出：** BDS 及双系统独立参考。

- [ ] 用 B1I 3.0 规范校验选用 SVID 的 2046 chip 码序列、D1 电文、BCH、交织和 NH 二次码；覆盖负号、位顺序与 1 ms／20 ms／子帧边界。
- [ ] 分别处理 GPST、BDT、UTC 的原点、周、秒和闰秒，测试跨周和跨日；禁止两个星座分别使用相同“周数”却不转换历元。
- [ ] 只选择 MEO/IGSO D1；遇到 GEO/D2 星历明确拒绝，不能沿用 D1 电文输出。
- [ ] 生成三种模式共用同一接收机位置、仿真接收历元和传播模型的参考向量；检查两路 RF 对应的频谱位置。
- [ ] 与有权使用的第二参考实现比较 PRN、电文与轨道；仅观看双系统定位成功不能替代这一步。

**运行：** `matlab -batch "addpath('matlab'); run_all('bds')"`，其中 matlab 为全局约束中的绝对路径。
**验收：** PRN、NH、编码电文逐位通过；BDS-only 的位置／多普勒检查达到 T02 的同类门限，时间转换往返在表示精度内一致，GEO/D2 输入被拒绝。

### T04：定点、采样率与滤波预算

**新增：** `matlab/+gnss/{synth_fixed,design_filters,quantize_epoch}.m`、`matlab/export_vectors.m`、`docs/numeric-budget.md`、`tests/vectors/manifest.json`。
**输入：** T02/T03 浮点参考；**输出：** 固定参数格式、滤波系数、小型确定性参考向量。

- [ ] 从 64 位模周载波相位、周期内 chip Q32.32、独立码周期计数、16 位有符号单星 IQ 开始扫描；明确步进／导数的小数位、幅度格式、舍入和饱和规则。
- [ ] 校验多星求和位宽：N 路有符号叠加至少增长 `ceil(log2(N))` 位，再统一缩放；幅度预算覆盖最坏同相峰值，不用 RMS 代替峰值。
- [ ] 评估 7.68→61.44 MS/s ×8 插值、±7.161 MHz 混频及模拟带宽候选；生成系数、通带/阻带、固定延迟和码相关损失报告。
- [ ] 与独立高采样浮点参考对齐，目标相关峰损失 ≤0.2 dB、插值镜像 ≤−50 dBc；这些是设计门槛，未达到则修改采样／滤波架构。
- [ ] 导出正负多普勒、分数初相、更新边界、周边界、幅度极值等向量，并在元数据记录采样率、规范版本、历元、量化、延迟、种子和哈希。

**运行：**

```sh
/opt/Polyspace/R2020b/bin/matlab -batch "addpath('matlab'); run_all('fixed'); export_vectors"
```

**验收：** 数值预算和频谱预算通过；所有后续 RTL 使用同一已冻结的定点规则。长计数器通过等效 48 小时边界测试，不允许约一小时后 chip 整数溢出。

### T05：可移植 PS 算法库与参数 ABI

2026-11-25 GPS软件子集已实现于 `app/gnss/`：RINEX2/SEM、同源量化、完整LNAV、传播、固定通道场景及样本符号事件；主机30分钟遍历、ARM交叉编译和独立MATLAB对照通过。2026-11-26 接通 GPS 定点、线协议及主机队列，见 [GPS1](../../ps-pl-abi.md) 和 [误差预算](../../ps-numeric-budget.md)。GPS 主机侧 30 分钟逐帧覆盖、E200 v4 板端短测已验证；板端八星长测已发起，BDT 和双系统协议尚未实现。

**新增：** `core/include/gnss_scene.h`、`core/src/{time,rinex,orbit,range,scene,gps_lnav,wire}.c`、`include/gnss_wire.h`、`tests/core/`、`tests/crossmodel/compare_epochs.py`。
**输入：** T02/T04 与 M0 ABI；**输出：** 主机和 ARM 相同的场景 API、可序列化 EpochFrame。

- [ ] 先编写 GPST/BDT 转换、RINEX 明确支持子集、无效／过期星历、GPS 电文和输出样本换算测试；不宣称支持尚未解析的 RINEX 消息类型。
- [ ] 实现 C11 场景库，无 GPIO、系统时间或 MMIO 依赖；浮点模型用 double，量化发生在帧编码边界。
- [ ] 定义 ABI 版本、长度、generation、apply_sample、通道快照、CRC 和符号事件块；明确 INIT 与 UPDATE，不通过 C struct 强制转换产生线格式。
- [ ] 拒绝坏长度、未知版本、NaN/Inf、重复 SVID、非法 mask、时间倒退和错误 CRC；通过主机模拟 PL 消费器检查队列规则。
- [ ] 生成 ≥30 分钟参数流及跨周测试；与 MATLAB epoch 输出逐字段比较，并测试高低字一致读写及编码往返。

**运行：**

```sh
cmake -S . -B build/host -DGNSS_TESTS=ON
cmake --build build/host -j4
ctest --test-dir build/host --output-on-failure
python3 tests/crossmodel/compare_epochs.py --case gps_static
```

**验收：** 电文位一致，量化帧与 MATLAB 一致；运行不读取墙钟。序列化长度和校验有独立固定字节向量。

### T06：PL 时间、参数队列与单星 GPS

**新增：** `fpga/rtl/{gnss_regs,gnss_epoch_queue,gnss_timebase,gnss_prn,gnss_symbol_queue,gnss_channel}.sv`、`fpga/sim/tb_{regs,queue,gps_channel}.sv`、`fpga/sim/run.py`。
**输入：** T04 参考向量与 T05 ABI；**输出：** 单星、原子参数切换、错误状态。

- [ ] 先写 AXI-Lite 随机背压／非同时 AW-W／WSTRB 测试，以及不完整帧、队列满、迟到帧、重复 generation 测试。
- [ ] 实现 64 位输出样本时间基准和一致快照、双缓冲提交、按样本号生效；跨域使用握手/FIFO，不逐位同步多位相位值。
- [ ] 实现 GPS PRN、符号事件游标、码 NCO、载波 NCO、正弦查表和幅度运算。UPDATE 不写相位，INIT 在明确的新 epoch 装载。
- [ ] 把不同码相位的符号边界分别测试；传播时延、码周期和电文时间不能共用一个未经偏移的 20 ms 全局计数器。
- [ ] 注入符号欠载、错误帧和复位，确认故障锁存、IQ 归零及重新装载行为。

**运行：** `make sim CASE=gps_channel`、`make sim CASE=epoch_queue`。
**验收：** 与定点参考延迟对齐后逐样本完全相同；背压不损坏帧，生效样本误差为 0；故障计数与输出静音均被 testbench 观察。

### T07：多星调度、插值和复合输出

**新增：** `fpga/rtl/{gnss_channel_bank,gnss_sum,gnss_interpolator,gnss_mixer}.sv`、`fpga/sim/tb_multisat.sv`、`tests/crossmodel/compare_iq.py`。
**输入：** 单星通道、T04 滤波系数；**输出：** 8 星 GPS 及为 16 星预留的参数化合成器。

- [ ] 先为时间复用设计绘制周期表，标记通道状态 RAM、流水线标签、双缓冲求和和输出 deadline；综合一个最小实例确认 LUT/DSP/BRAM 预算。
- [ ] 实现参数化 bank，测试全通道与单通道结果之和一致、通道不会串状态、边界更新不会混合两个 epoch。
- [ ] 实现插值、频移、总幅度缩放、舍入饱和和削顶计数；GPS-only 仍保留双系统候选 RF LO 对应的数字偏移。
- [ ] 用同相极值、随机相位和关开星向量验证最坏位宽；正常测试向量不削顶，故意超幅时计数准确。
- [ ] 保存资源、流水线延迟与频谱结果；16 星能力先做综合评估，不能仅由 8 星结果推断。

**运行：** `make sim CASE=multisat`、`python3 tests/crossmodel/compare_iq.py --case gps_8sv`。
**验收：** RTL／定点模型逐样本一致，浮点相关与滤波满足 T04；目标器件初步综合可容纳，所有输出 deadline 可证明。

### T08：独立 E200 FPGA、TX 适配和低层软件

**新增：** `fpga/board/e200/{e200_gnss_top.v,pins.xdc,timing.xdc,create_bd.tcl,create_project.tcl}`、`fpga/rtl/{gnss_tx_bridge,gnss_watchdog}.sv`、`app/{radio_tx,pl_device}.c`、`app/radio_vendor/`、`firmware/board/e200/`。
**输入：** M0 来源清单、T07 合成器；**输出：** 独立 XSA/bit、TX 诊断应用及固件候选。

- [ ] 按来源清单导入 PS/DDR、E200 EMIO 网络、SPI/GPIO、AD9361 数字校准及最小 IP；保留被 no-OS 实际访问的 ADC/DAC 寄存器和测试路径。
- [ ] 独立连接 TX1 IQ，定义 16 位内部数据到 12 位 AD9361 的位对齐；通过确定码字证明有符号值、I/Q 次序和 TX1/TX2 次序，不能照搬 RX 左移约定。
- [ ] 替换/包装当前静默丢数的 TX FIFO：空读／满写计数、零样本输出、启动预填充、停机及复位；用 ADC/业务静音条件也验证 DAC 校准仍可运行。
- [ ] 建立内核设备或 UIO MMIO 访问、资源独占、写入顺序、64 位快照及硬件 ID 检查；GNSS daemon 是唯一 RF 控制者。
- [ ] 增加 TX pin/路由控制、采样率、带宽、LO、衰减、DAC 数据源选择和回读；初始化阶段保持业务静音，成功后才能 ARM。
- [ ] 运行 RTL 系统仿真、综合、布局布线、DRC、CDC、I/O 时序分析；保留未关闭问题，不把内部 WNS 正值等同外部接口签核。
- [ ] 在有权操作的屏蔽／同轴台架上先校准接口，再发可识别的低功率单音/PRN，测量频率、I/Q 镜像和连续性；保存 bit、XSA、软件、测量和仪器配置哈希。

**运行：** `make fpga BOARD=e200`、`make firmware BOARD=e200`、`make sim CASE=tx_bridge`；硬件步骤使用 T01 冻结后的实验配置逐项执行。
**验收：** 无未解释时序/CDC 错误；实板接口校准和 TX 路由通过，波形连续，注入失效会静音并返回 FAULT。未完成实板实验只能标为构建候选。

### T09：PS 自主 GPS 场景与定位闭环

**当前执行 T09-SDR：** 完成 CLI、场景计算/预取、按样本启动、板端耗时和压力/故障测试。通过数字向量对照、IQ 捕获和仪器测量验证自主连续输出，不依赖外部 GNSS 模块。下面的 GPS-only 定位、TTFF、C/N0 项为后置的 T09-DUT；T09-SDR 通过后仍不把完整 T09 勾为完成。

**新增：** `app/{main,scheduler}.c`、`tests/system/{run_receiver,parse_receiver,run_soak}.py`、`scenarios/gps_acceptance.json`。
**输入：** T05 场景库、T08 硬件；**输出：** 不依赖 PC 送 IQ 的 GPS 模拟器。

- [ ] 定义 CLI：`gnss-simd validate --scene ...`、`gnss-simd run --scene ...`、`gnssctl status`、`gnssctl stop`；单一配置文件描述仿真历元、位置、星历、功率及模式。
- [ ] 每 100 ms 计算参数，预填充至少 500 ms；符号缓存和参数缓存都覆盖已预取时间，PS 调度延迟不改变 apply_sample。
- [ ] 启动顺序：静音／硬件校验→RF 初始化与校准→装载场景/符号/INIT→预填充→选择明确输出样本启动；任一步失败停留静音。
- [ ] 在 E200 上记录单次计算、编码和提交耗时分布。工程目标 p99.9 <20 ms、最大 <50 ms/100 ms 周期；若达不到，先优化/提高预取裕量并重验，不宣称 Linux 具有硬实时保证。
- [ ] 使用 GPS-only 接收机配置验证实际 PRN、位置、仿真时间、TTFF、C/N0 及连续 1 小时无失锁；参数边界相位无跳变。
- [ ] 压力测试 CPU、网络、日志和存储负载；杀死服务、暂停计算及注入 CRC 错误，确认 watchdog/晚帧静音且产测报无效。

**验收：** PC 可以只监控而不供 IQ；GPS 位置达到 M0 指标，参数无欠载、无削顶；错误场景不能产生 PASS。

### T10：PS/PL 北斗 D1 扩展

**新增：** `core/src/bds_d1.c`、`tests/core/test_bds.c`、`fpga/sim/tb_bds_channel.sv`；**修改：** `core/src/{rinex,scene,time}.c`、`fpga/rtl/{gnss_prn,gnss_channel_bank}.sv`。
**输入：** T03 向量及已验证 GPS 链路；**输出：** 自主 BDS-only D1。

- [ ] 移植 BDS 轨道/时钟和 D1 电文，明确拒绝 GEO/D2；将 BCH/NH/交织优先保留在 PS，PL 消费带时标的最终符号。
- [ ] 验证 2046-chip 周期、分数码相位、NH 相位、发射时间和电文缓存跨块边界。
- [ ] 单星 RTL 对照后扩至 8 星，执行 BDS-only 射频验证；接收机禁用 GPS 或使用可证明 BDS 独立解算的诊断输出。
- [ ] 确认能使用目标 SVID 与星历、时间相同，记录实际参与解算的卫星，而不只读取一张卫星视图。

**运行：** `make sim CASE=bds_channel`、`ctest --test-dir build/host --output-on-failure -R bds`。
**验收：** 电文及 RTL 向量通过，BDS-only 独立定位达到 M0 指标；GPS 回归结果保持通过。

### T11：16 通道双系统联合与时间一致性

**新增：** `tests/system/test_dual.py`、`scenarios/dual_acceptance.json`；**修改：** `fpga/rtl/gnss_channel_bank.sv`、`app/scheduler.c`。
**输入：** 两个已通过单系统的路径；**输出：** 8 GPS＋8 BDS 同时输出能力。

- [ ] 启用双通道组、两个插值支路及频移求和，比较系统分别开启和联合开启时的各星幅度与频谱。
- [ ] 从同一接收历元生成所有卫星参数，验证 GPST/BDT、传播延迟、流水线延迟和码/电文对齐。
- [ ] 测试 GPS→联合→BDS 场景切换：若采用重新启动必须生成新 epoch 并标记测量区间；不承诺连续切换无失锁。
- [ ] 重新实现和检查 16 星最坏资源/时序、PS 耗时、参数预取与功耗温升。
- [ ] 完成三种模式各 1 小时初验及联合 8 小时连续试验；记录所有状态计数，不以“最后仍有定位”替代全程检查。

**验收：** 三种模式均有独立证据，联合时两系统卫星均被目标模块使用；无欠载/削顶/参数错误，误差满足冻结指标。单板资源不达标时先调整共享调度并重验，不默认减少已承诺通道数。

### T12：功率校准与产测自动化

**新增：** `calibration/format.json`、`tools/production_test.py`、`tests/system/test_production_logic.py`、`docs/{rf-calibration,production-test}.md`。
**输入：** M0 测试指标、T11 稳定信号源及计量设备；**输出：** 可追溯 PASS/FAIL/INVALID 报告。

- [ ] 建立 DUT 输入端参考面，记录线缆、固定/步进衰减、隔直、夹具和温度；确认 DUT 天线偏置不进入 SDR 输出。
- [ ] 校准两个实际 RF 频点与所用档位：可用已知数字幅度单音测量传递增益，再以已知各星数字 RMS 推算单星功率，验证组合总功率和削顶余量。
- [ ] 区分 AD9361 设置衰减、数字幅度、单星 RF 功率、复合总功率和接收机报告 C/N0；不把它们视为相同量。
- [ ] 自动流程：读 DUT 序列号/固件→配置系统/冷启动→确认源 READY/RUNNING→采集接收结果→功率切档→判定→保存原始数据。
- [ ] 合格/已知缺陷样机重复测试建立各系统 C/N0 与 TTFF 门限；源故障、校准过期、DUT 通信失败分类为 INVALID，不计为模块性能 FAIL。
- [ ] 存档场景/星历/bit/软件/校准版本、DUT 配置、实际卫星、位置/时间/TTFF/C/N0 及整个试验窗口的源状态。

**验收：** 功率校准误差目标 ±1 dB（取决于仪器和链路预算）；判定测试覆盖 PASS/FAIL/INVALID、阈值边界、源故障和日志缺失；同一良品重复结果落在冻结的重复性范围。

### T13：固件交付、重建和 E310 后续接口

**新增：** `firmware/Makefile`、`firmware/board/e200/`、`tools/package_release.py`、`docs/{build,operator-guide,release-checklist}.md`。
**输入：** 所有通过的阶段证据；**输出：** E200 首版可部署包及重建记录。

- [ ] 构建含 GNSS 服务的独立镜像；不启动 FPV 服务，不在启动脚本里无条件发射。服务就绪和业务启动分别控制。
- [ ] 固定 no-OS/内核/Buildroot/IP/规范/参考数据版本，归档有效源码及许可；硬件 XSA、bit、设备树与软件 ABI 必须一致。
- [ ] 在不读取参考目录的环境执行全量构建，验证检查和打包脚本会拒绝错误板卡、ABI 和失配 XSA。
- [ ] 发布包包含启动文件、默认静音场景、校准文件模板、状态/停止命令、接收机适配说明、已验证硬件版本及未支持能力。
- [ ] 保存 8 小时试验、三种模式记录和全部回归；文档分别标注仿真通过、实现通过、实板通过，不混用。
- [ ] E310 移植只预留 board profile；以后单独核查其 LVDS 时序、GPIO、TX 开关、网口/DDR 和功率，再单独验收，不因共用 7020 宣称兼容。

**验收：** 重建和上电流程可重现、默认静音、产测记录可追溯，用户可根据文档启动/停止/诊断；全部发布条件逐项有证据。

## 四、测试证据清单

| 层级 | 关键证据 | 不能替代的后续验证 |
| --- | --- | --- |
| MATLAB 浮点 | PRN/电文、轨道/时延、多普勒、双系统时间 | 定点和 RTL |
| MATLAB 定点 | 误差、频谱、相位更新、滤波延迟、位宽 | 时序/CDC 和硬件 |
| C/ARM | 参数流、电文位、编码、运行时间分布 | DAC 实际连续输出 |
| RTL | 逐样本相等、原子生效、FIFO/故障、长计数 | 模拟射频质量 |
| FPGA 实现 | LUT/FF/BRAM/DSP、WNS/WHS、DRC/CDC/I/O | 真实 LVDS 校准和板卡测试 |
| 实板与 DUT | 三模式定位、校准功率、8h 无源错误 | GEO/D2/B1C、计量级灵敏度或授时 |

每个阶段的 `artifacts/<stage>/manifest.json` 记录输入/输出 SHA256、工具版本、命令、退出码、日期、参考面和未完成项。算法参数改变后重跑受影响的模型→RTL→硬件链路，不只更新一份 MATLAB 图。

## 五、工作量与顺序建议

以下为一名熟悉 Zynq/ADI 的开发者、板卡/接收机/测量设备就绪时的粗估，不是排期承诺：

| 工作包 | 粗估人周 |
| --- | --- |
| M0 基线与依赖 | 0.5–1 |
| M1 双系统模型、数值与 PS 基础 | 2–3 |
| M2 GPS RTL | 1.5–2.5 |
| M3 E200 集成与自主 GPS | 1.5–2.5 |
| M4 北斗与联合 | 1.5–2.5 |
| M5 校准、产测与交付 | 1–2 |
| 总计 | 约 8–14 人周 |

最主要的不确定性：E200 实装版本/时钟/接口、BDS 目标模块兼容性、独立电文验证、定点滤波误差及 RF 计量条件。建议先完整完成 T01/T02，取得首批模型向量后再细化 RTL 子任务和工期。

## 六、最初计划编制的验证记录（实施前）

下列记录保留最初调研时状态；2026-11-25 后续实施的最新验证见 `../../progress.md`。

- 只读检查了现有源文件、构建配置和本地实现报告，未修改现有业务实现。
- MATLAB R2020b 实际批处理启动成功，基础计算成功，四项许可证检测均为 1；还未运行 GNSS 算法或设计滤波器。
- Vivado 2022.2、ARM GCC 路径以及 Icarus/Verilator/CMake 命令存在；本轮未执行 GNSS 综合、固件构建、JTAG、RF 发射或接收机验证。
- GPS/北斗规范、ADI 接口文档和参考项目已查阅；北斗官方 PDF 服务器读取失败，使用官方署名镜像核对，M0 保存可追溯规范副本。
- 本文中的目标命令、接口和新项目目录是拟定的实施契约，不是已实现功能。
