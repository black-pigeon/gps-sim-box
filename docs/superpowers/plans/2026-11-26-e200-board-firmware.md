# E200 独立板级固件首版

目标：在 `gps_sim` 内构建 E200 独立 SD 启动包，串口登录后读取 PL 标识，保留 AD9361 控制和定时验证所需的板级接线。此版不接 GPS1 队列、不生成导航信号。复用 FPV 的板级设置和启动顺序；不消费其 bit、XSA、内核或根文件系统成品。

1. 从 E200 参考导入 PS7 配置、外部引脚和 ADI 数字接口 IP，记录哈希。通过 Vivado 2022.2 构建新的 BD：100 MHz GP0、200 MHz IDELAY/GEM 参考、AD9361 `0x43c00000`、只读板壳标识 `0x43c10000`。保留 EMIO SPI/GPIO 和 PS GEM0；不导入 FPV 数据面、CDC 例外和参考驯服环。应用 DAC 输入、外部 TX 控制固定为零。先仿真顶层绑线，再综合、实现、检查 STA/CDC并导出含 bit 的 XSA。
2. 固定提交准备上游源码，从 XSA 生成 FSBL、Linux DT；独立构建 U-Boot、Linux、Buildroot。U-Boot 从 SD FAT 分区加载同一个 XSA 的 bit 再启动 Linux。Linux 只提供串口启动和手工 PL 标识诊断，离线 `gnss-ps` 静态程序可手工运行。无开机射频初始化。
3. 校验产物来源、压缩根文件系统、DT 与 U-Boot 载入布局；生成带哈希的 SD 启动文件包。实板启动、网口、SPI/数字接口和物理静默另行验收。此次不写现有 SD 卡或 Flash。
