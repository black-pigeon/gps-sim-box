# 本地依赖与来源审计

本项目在 2026-11-25 从 `fpv_capture` 导入最小控制库和板级参考，固定参考仓库 HEAD 为 `5b0318bc99cdda4a1cf5314b3dd3d33f43c477aa`。该仓库的 FPGA/XDC 文件部分受忽略规则影响，逐文件 SHA256 是必需证据。

公开依赖清单保存在 `reference/source-manifest.json`，当前 52 个输入文件。验证入口为 `make verify-sources`，只读取项目内文件，不读取参考目录。另有 3 个 FPGA 板级约束保留在本地，其独立清单位于被忽略的 `reference/e200-board/source-manifest.json`；不作为公开软件构建的必需输入。来源地址是元数据，不是构建路径。

| 目录 | 用途 | 修改方式 |
| --- | --- | --- |
| `app/radio_vendor/` | no-OS、Linux SPI/GPIO、板级默认值和控制函数 | 当前按导入字节保持不变；业务封装写在外层 |
| `reference/e200-board/` | 本地私有的 E200 引脚及原有约束审计输入 | 不纳入 Git；尚未直接用于 GNSS 顶层；不能照搬 capture CDC 约束 |
| `firmware/versions.mk`、`firmware/sources.lock.json` | 后续固件的版本基线 | 独立 E200 构建器读取 `sources.lock.json`，无参考目录软链接 |
| `firmware/board/e200/u-boot/` | UART/内存/网口等基础启动参考 | 与独立硬件导出、FSBL 和 Linux DT 配套使用 |
| `reference/gps-sdr-sim/` | MIT 独立算法对照和归档星历 | 不链接到最终固件；通过 test-only C adapter 生成向量 |
| `reference/multi-sdr-gps-sim-core/` | MIT固定导航核心及SEM参考 | 原文件不改；生产PS适配层复用，保留全部来源哈希 |

GPS-SDR-SIM 固定提交：`28ca29a6719475195e3aabd5930c4ed02d67190f`。完整 LICENSE 随同源码保留。归档 `brdc0010.22n` 的历元是 2022-01-01，测试始终使用匹配的历史 GPST；没有用墙钟将它伪装成当前星历。

ADI 文件保留原有版权和许可头。其中部分许可要求在 ADI 器件上运行或连接 ADI 器件；本项目的 AD9361 目标符合预期使用场景，发布时仍需逐文件保留声明。原工程中没有独立许可头的本地板级包装文件，记录来源但不擅自替作者添加开源授权。

导入控制库仍使用 `e200_*`/`fpv_*` 的原始名字以保持哈希不变，不表示导入了 FPV 视频或 Web 功能。已编译为静态库并在主机测试中验证真实链接依赖；未执行 `e200_radio_init()`，没有硬件控制或发射。

必须在后续 TX 集成处理的差异：

- 参考 FPV 顶层将业务 TX 数据和 valid 置零，没有现成连续业务发射。
- IQ 时钟转换器存在静默丢弃/停读路径，需要加错误计数、预填充和故障静音。
- TX 的 16→12 位对齐必须用测试码字验证；不能由 RX 格式推断。
- no-OS 自动数字校准依赖 ADC/DAC 寄存器及内部测试路径，需要保留。
- E200 PLL 辅助逻辑、EMIO 网口、外部 I/O/CDC 约束必须按新顶层审核。

最终固件源、驱动、板级配置、FPGA 工程和产物将继续落在本项目中。`/opt/Polyspace` 和 `/opt/Xilinx` 是工具安装，不是隐含的项目源码依赖。

规范资料另见 `reference/specifications.json`：7 份官方 PDF 的来源、版本和内容哈希独立于代码导入清单记录。PDF/提取文本保存在忽略的 `build/document-cache/`；不作为软件构建必需依赖，也不随源码再分发。

multi-sdr-gps-sim的8个固定文件（含SEM读取源与归档测试输入）由同一清单校验，MIT声明完整保留；直接C复用方式、适配差异和后续模块路线见 `multi-sdr-reuse.md`。用户提供的可变参考checkout保持只读且忽略，不是构建依赖。
