# E200 FPGA 分层与 IQ 时钟参考

`gps_sim` 采用 `fpv_capture` 的分层方式：手写 `e200_gnss.v` 实例化 `system_wrapper`，应用模块在同一层直接例化。应用 RTL 可单独仿真；修改应用模块无需把它重新封装为 BD Module Reference。Vivado 源码和构建均保留在 `gps_sim` 的本地忽略路径，构建不依赖 `fpv_capture` 目录。

## 12 路开发工程

在 Vivado 2022.2 中打开 `fpga/e200_gnss/vivado/project/e200_gnss/e200_gnss.xpr`。工程引用 `vivado/source/` 中的 RTL、板级约束和 IP，以及 `vivado/project/` 中的三份 ROM `.mem`。重新生成工程使用 `vivado/source/build.tcl` 和 `v4-offset-iq` 构建档。脚本默认生成统一寄存器版，可用 `E200_GNSS_UNIFIED_REGS=0` 单独重建旧 GPIO 版本；不要覆盖正在使用的工程。已部署板卡仍使用 [Web12 发布基线](../firmware/releases/e200-web12-20261130/README.md)。

| 层 | 职责 |
| --- | --- |
| `system.bd` | PS7、FCLK 和复位、AXI 互连、AD9361 和以太网。PS 的 GP0 只有 AD9361 和 GNSS 寄存器两个地址窗口。 |
| `e200_gnss.v` / `e200_gnss_regs.v` | 手写顶层把导出的 AXI4-Lite 接到统一寄存器模块。ID、邮箱、会话、Trace 和参考时钟控制都使用同一地址窗口。 |
| 波形引擎、低速控制和 DAC 桥 | 继续使用原有的模块划分、时钟、复位和跨时钟接口。邮箱和会话的命令与应答不变。 |
| PS 用户态 | 通过设备树暴露的一个 UIO 映射访问统一寄存器，校验 shell 和 ABI 后再访问功能偏移。 |

参见[寄存器表及 PS/PL 构建说明](../firmware/releases/e200-unified-regs/README.md)。`fpga/e200_gnss` 根目录的早期脚本保留给旧档回归；新工作在 `vivado/source/` 中开展。

## FPV 的 245.76 MHz 与 61.44 MHz

可读参考是 `fpv_capture/fpga/e200_fpv/src/e200_fpv.v` 中的 `u_ad9361_iq_clock_convert`，以及 `lib/iq_framework/ad9361_iq_clock_convert.v`。E200 的该构建用 `BUFR /4 → BUFG` 生成 radio 时钟。ADC/DAC 的 `valid` 规定接口样本节拍；双时钟 FIFO 搬运由 `{Q1,I1,Q0,I0}` 拼成的 64 位成组字。**245.76 MHz 是接口时钟；61.44 MHz 是分频后的 radio 时钟。** 该模块不插值、不抽取，也不能靠 FIFO 长期吸收独立源之间的平均速率差。在这个 FPV 顶层，TX 源的 `valid` 和样本被绑零；实际参考是分层、时钟和数字搬运，不是 FPV 已经验证了这条 TX 路径。

对 GPS，若后续选用 61.44 MS/s 的 AD9361 样本节拍，则现有 7.68 MS/s 基带到它是 **8 倍 IQ 插值**，与接口时钟四分频是两件事。接入前要独立验证插值滤波、增益、延时和镜像，并让连续 IQ 生产节拍跟随 DAC 样本关系；不能把现有 100 MHz 域自由运行的 7.68 MS/s 数据直接送进 FIFO 并假定长期同步。建议台架先用与 DAC 节拍关联的固定向量，验证时钟、顺序和故障静音，再单独选择 GPS 的输出速率方案。

## 旧档验证记录

普通 v4 与 v4 DMA 版分别完成布局布线并导出 XSA；已有约束下建立时间余量分别为 +0.172 ns 和 +0.134 ns，保持时间余量分别为 +0.025 ns 和 +0.035 ns。新旧硬件交接的地址范围和 DMA 参数一致。v3 与 v4 ILA 版验证了 Vivado BD 生成和外部顶层端口连接；v2 板壳/邮箱、v3 波形、v4 多星和 DMA 采集软件/RTL 回归通过。本轮未刷板或验收真实 RF I/O。
