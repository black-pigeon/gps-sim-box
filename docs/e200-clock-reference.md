# E200 外部时钟参考与 61.44 MSPS 发射

E200 公版 J18 `PPS/10M` 通过 `PPS_IN_EXT` 进入 FPGA。板载 40 MHz 同时驱动 AD9361 参考输入和 FPGA。FPGA 将其倍频至 200 MHz，分别用 10,000,000 个 10 MHz 周期或相邻两个 PPS 上升沿界定计数窗。单窗计数分辨率为 5 ppb。PPS 模式只校准频率，导航场景的 UTC 历元由场景配置决定。

`v4-clock-ref` 保持原 7.68 MSPS 零中频链路。`v4-offset-iq` 在 AD9361 DAC 域使用 8 相插值滤波器，每相 12 个系数，输出 61.44 MSPS。数字移频为 +15.36 MHz，AD9361 TX LO 设为 1560.06 MHz，合成后中心为 1575.42 MHz。板端程序通过 shell 能力字选择采样率、LO 和模拟滤波带宽。新 RTL 均在手写顶层，Block Design 导出 AXI GPIO 连接。

| Bitstream | 能力字 `0x43c10008` | 建立时间裕量 | 保持时间裕量 |
| --- | --- | ---: | ---: |
| `v4-clock-ref` | `0x434c4b01` | 0.070 ns | 0.036 ns |
| `v4-offset-iq` | `0x434c4b02` | 0.016 ns | 0.052 ns |

计数和有效状态通过 XPM 握手跨域。Vivado CDC 对 PLL 丢锁和 PS 复位合并后进入异步复位同步器的路径报告 CDC-10。该同步器异步置位、同步释放。参考引脚的三级同步器被识别为 CDC-3。导航 RF PA 仍由播放会话状态机控制。

## 构建和操作

在 `gps_sim` 下运行以下命令。两个构建档均可单独制作为 SD 启动文件，复用 `192.168.3.122` 的实验室根文件系统。目录内的 `SHA256SUMS` 可在复制前校验。板端射频诊断程序由主机 runner 单独传入 RAM。

```bash
make -C firmware fpga-clock-sim
make -C firmware clock-bootfiles CLOCK_PROFILE=v4-clock-ref
make -C firmware clock-bootfiles CLOCK_PROFILE=v4-offset-iq
```

装载候选位流后，可用 `clock-ref.py` 观测或校准。上电默认测量 10 MHz，不主动写 DAC。10 MHz 与 PPS 共用同一物理输入，按 GPSDO 实际接入的信号选择 `--reference`。`discipline` 先实测 DAC 斜率再有限幅地修正。校准运行在主机进程中，结束后 DAC 保持最后的码值。外部参考失效时停止写入。输入失效及 PPS 切换已在仿真中验证，实板此次使用 10 MHz。

```bash
python3 tools/e200/clock-ref.py measure --samples 10
python3 tools/e200/clock-ref.py discipline --center 45500 --probe 2048
python3 tools/e200/clock-ref.py measure --reference pps
```

现用数字 v4 SD 可通过 RAM runner 加载时钟候选，结束后恢复 SD 中的位流。下面用本次台架测得的 DAC 码复现 61.44 MSPS 屏蔽箱试验。重启、温度变化或换板后可重新测定码值。

```bash
E200_NAV_CLOCK_PROFILE=offset-iq \
E200_NAV_CLOCK_BUILD=build/e200-offset-iq-release \
E200_NAV_CLOCK_DAC=45532 E200_NAV_RF_SHIELDED=yes \
tools/e200/run-lvds-check.sh --nav-rf
```

## 2026-11-27 实板记录

GPSDO 10 MHz 已接到 E200。自由运行的频偏约 −3.03 ppm。实测 DAC 调谐斜率约 +0.238 ppb／码，码值 45532 时连续 25 个一秒窗的频偏中位数为 0 ppb，范围为 −15 至 +5 ppb。仪表的 0 ppb 表示当前测量分辨率内的结果。频偏原始数据在 `artifacts/e200-clock/` 中的 `discipline-retry.jsonl`。

E316 板载 u-blox 在同一屏蔽箱、71.75 dB TX 衰减下接收 GPS 场景 (48°, 2°)。每组播放 70 秒，保留接收机状态，开播前均观察到无三维解。首个匹配解时间从 E200 ARM 启动边界计，主机与板端时钟映射有约四分之一秒窗口。每组完成 700 帧、537,600,000 个输入样本及尾部排空，基带发生器报告削顶为 0。

| 组别 | 匹配三维解 | 首个匹配解 (s) | 水平 RMS (m) | 最大水平误差 (m) | 参与解算卫星 C/N₀ 中位数 (dB-Hz) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 7.68 MSPS，DAC 中点 | 56 | 14.614 | 1.325 | 1.485 | 46 |
| 7.68 MSPS，GPSDO 校准 | 51 | 20.300 | 1.103 | 1.715 | 47 |
| 61.44 MSPS，GPSDO 校准和数字移频 | 57 | 14.139 | 1.262 | 1.572 | 46 |

原始记录见 `artifacts/e200-clock/position-ab.IwJKgc/`。本次确认频偏改善和 61.44 MSPS 发射链路可定位。每组只有一次试验，指标变化尚不足以判断定位精度或捕获性能改善。本振泄漏功率还需用频谱仪独立测量。试验后板上恢复数字 v4 位流，SD 卡内容没有改动。

后续仅针对 GPS L1 的 61.44 MSPS 验收、历史数据复算和受控复测顺序见 [61.44 MSPS 定位基线](e200-gps-6144-validation.md)。

## 61.44 MSPS 常驻位流与后台校准

旧 RAM 诊断每轮通过 FPGA Manager 加载候选位流，退出再恢复数字 v4。每次加载都清空参考测量窗、序号和 DAC 控制状态。`discipline` 是一次性校准，退出后只保持最后写入的 DAC 码。AD9361 的 TX LO 锁定检查是另一件事，仍保留在射频会话中。

常驻模式从已验证的 `images/e200-offset-iq-lab/` 启动，在同一开机周期内复用 FPGA 位流。启动包位流与 `build/e200-offset-iq-release/e200_gnss.bit` 一致。SD 更换并启动后，先按板上实际外部输入完成一次校准。在主机上运行；以下按此前台架的 10 MHz、DAC 中心和实测斜率举例，换板或参考方式后使用该板的测值：

```bash
python3 tools/e200/clock-ref.py discipline --reference 10mhz --center 45532 --probe 2048
python3 -u tools/e200/clock-ref.py track --reference 10mhz --center 45532 --probe 2048 \
  --slope-ppb-per-code 0.238
```

每块板只运行一份 `track`，放在主机的独立终端或进程服务中持续运行。它默认每批取 5 个不同测量窗的中位数；在 ±10 ppb 死区内不写 DAC，超出后按实测斜率和有限步长修正。`--iterations` 可选，仅用于限次检查。参考失效时不改 DAC；恢复后等有效新测量窗，先确认恢复再继续微调。跟踪中的 SSH 读操作失败时，`track` 会记录 `holdover` 并每隔 2 秒重试；网络恢复后先确认板子仍在同一次开机、参考模式和 DAC 码未变，再重新收集一批新测量窗。第一批仅确认恢复，后续才继续微调。如果板子重启、DAC 状态变化，或写命令已发出但回执丢失，跟踪会退出，避免盲目重发。进程停止期间，板端保持最后一次写入的 DAC 码，不再补偿温漂。若台架实际输入为 PPS，首次初始化和后台跟踪均使用 `--reference pps`。

可随时用只读命令查看当前参考和 DAC 状态。`ready` 表示本次快照中测量窗有效、参考模式匹配、DAC 已初始化且空闲；它不是频偏达标判定，也不要求先等待新的 PPS 或 10 MHz 测量窗。

```bash
python3 tools/e200/clock-ref.py status --reference 10mhz
```

### 12 路网页镜像重启后报 `preflight`

12 路 `web-session` 镜像会在开机时启动网页和发射监督器，并保留镜像内的衰减许可配置。FPGA 在每次上电或全板重启时重新加载，DAC 初始化状态随之清空；镜像没有板端开机恢复任务。同一次开机内反复启停发射会话不重置该状态。即使网页正常，发射预检仍会在 DAC 未初始化时拒绝启动。状态页的 `failed / preflight` 是上一次启动请求的结果，恢复时钟后不会自行刷新为 `idle`。

对现有 10 MHz 台架和 `0x474E000C` 这块 E200，在主机项目根目录运行以下命令。先核对 `reference_valid=true`；仅在 DAC 为 `null` 且没有别的时钟跟踪进程时，恢复本机已验证的 DAC 初值 45790。此操作不启动发射。

```bash
clock_tool=artifacts/e200-ps-pl/expanded-lane-spike.GMtG0T/rf-lane-ab/clock-ref-ab.py
python3 "$clock_tool" status --reference 10mhz --expected-shell 0x474e000c --known-hosts ~/.ssh/known_hosts
python3 "$clock_tool" set-dac --reference 10mhz --expected-shell 0x474e000c --known-hosts ~/.ssh/known_hosts --code 45790 --samples 3
python3 "$clock_tool" status --reference 10mhz --expected-shell 0x474e000c --known-hosts ~/.ssh/known_hosts
```

末次读回应为 `dac=45790`、`ready=true`。2026-11-30 的一次板端复核中，重启后的 10 MHz 测量有效，但 DAC 状态为零；恢复后 3 个频偏样本为 −20、−15、−30 ppb，FPGA 邮箱保持空闲。这只验证了时钟预检的恢复，没有启动发射或检查接收机定位。

同一开机周期内重复运行 GPS L1 测试，在隔离台架上使用原来已确认的射频路径。主机需指定和 SD 位流匹配的候选构建，不传每轮 DAC 码：

```bash
E200_NAV_CLOCK_PROFILE=offset-iq \
E200_NAV_CLOCK_BUILD=build/e200-offset-iq-release \
E200_NAV_CLOCK_RESIDENT=yes E200_NAV_CLOCK_REFERENCE=10mhz \
E200_NAV_RF_SHIELDED=yes tools/e200/run-lvds-check.sh --nav-rf
```

常驻会话检查 SD 位流校验和、运行中的 PL 能力字、预期参考模式和一个有效测量窗及已写入的 DAC 状态。就绪则直接进入射频准备；未就绪则退出，交由时钟初始化或后台跟踪恢复后重新启动会话。会话只装卸临时设备接口，仍完成 AD9361 初始化和发射结束清理。`board.log` 中的 `Resident GPSDO before/after` 和 `PRESERVED resident clock PL` 用于检查首尾参考状态；`track` 日志中看测量序号和频偏。参考序号为 12 位，比较前后以 4096 取模。参考有效表示测量窗可用，是否达到频偏目标以跟踪日志的 `error_ppb` 为准。

板上验收：同一开机周期连做两轮，确认测量序号跨轮递增、DAC 已写标志保持、两轮结束均有 PL 保留与射频清理记录。空闲且保持跟踪时再做参考断开和恢复对照，记录断开期间 DAC 码保持、恢复后的观测和频偏回稳过程。不要在常驻会话与跟踪期间使用会重载位流的诊断。此次主机只读检查读得当前板上能力字 `0x00000000`，以上常驻路径仍待使用 61.44 MSPS SD 启动包后实机验收。

2026-11-28 已经通过网口更新 E200 的 SD 位流并重启，两轮 120 秒 GPS L1 屏蔽箱播放均以 61.44 MSPS 完成。两轮在同一次开机内，10 MHz 测量序号分别从 94 到 216、253 到 375，跨轮增加 37；参考有效、DAC 已写标志保持，后台跟踪继续微调 DAC。两轮期间共记录 260 个频偏样本，范围 −30 至 +30 ppb，中位数 −5 ppb。测试后确认 PA 关闭、TX LO 关闭、DAC 输出置零、临时 SPI 驱动卸载。外部参考未拔插，PPS 模式未在板上单独测试。

E316 未做冷启动。两轮首次场景内有效 3D 分别为 112.55–112.82 s 和 14.36–14.62 s；连续五历元水平误差不超过 5 m 的确认时间分别为 116.52–116.79 s 和 17.53–17.80 s。第一轮有两条原始 3D 报文的 GPS 日期晚一周，按场景窗口排除。以上结果用于验证常驻会话可重复发射，不用于量化冷启动或定位提速。证据与更新前备份见 `artifacts/e200-clock/resident-board-20261128.U6j28P/`；SD 回滚目录为 `backup-pre-offset-iq-20261128/`。

常驻会话的 `Resident GPSDO before/after` 新增板端 `uptime`，同一时基下可与 `nav.log` 的 `INIT_START`、`INIT_DONE`、`ARM_ACK` 对齐。当前主机 `track` 继续负责晶振驯服；迁移到板端开机服务前，需要先切换 DAC 写入所有权，再验证断参考保持和恢复后续跟踪。61.44 MSPS 下的带宽对照见 [GPS 验证](e200-gps-6144-validation.md#6144-msps-档内的-tx-带宽对照)。
