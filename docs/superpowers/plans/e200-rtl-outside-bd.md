# E200 FPGA 分层调整

目标：沿用 `fpv_capture` 的板级壳与应用 RTL 分层。PS、复位、AXI、ADI、以太网、DMA 和 ILA IP 留在 BD；GPS1 邮箱/波形和 IQ 采集放到外层 RTL。PS 地址、复位、SC16 格式、AXIS 握手和当前射频关闭状态保持兼容。

- 通过 `system_wrapper` 暴露 FCLK0、同步低有效复位和 GPIO 数据。RTL 顶层按构建档选择 v2、v3、v4；调试档另接 IQ 采集或 ILA 探针。
- DMA 仍在 BD 并保持地址、HP0、IRQ 和数据宽度；SC16/TKEEP/TLAST 与背压经过外露 AXI4-Stream。
- 将硬件抽象与采样时钟适配分开。比较 FPV 现有代码，记录参考接口和 GPS 仍需决定的插值、持续时钟关系与板级时序。
- 验证板壳绕线、数字回归和至少 v4 DMA 的工程生成；不刷板、不替换已验收镜像。
