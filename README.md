# E200 GPS／北斗信号模拟器

本仓库包含 PS 与主机软件、算法模型、固件配置、文档和测试。GPS FPGA 实现（RTL、Vivado 工程、板级约束、位流及硬件导出）和成品固件保留在本地。主机软件、ARM 软件和 MATLAB 模型可独立构建或验证；从源码制作可启动的 E200 固件需要配套的私有硬件工程或硬件导出。

目标是在 E200 上由 Zynq PS 计算卫星和场景参数、PL 连续生成 GPS L1 C/A 与北斗 B1I/D1 信号，供 GNSS 模块传导式产线测试。

当前状态：GPS L1 C/A 已在 E200 台架验证接收机定位。公开的软件部分包括 RINEX/SEM 读取、GPS LNAV、轨道传播、多星场景、定点参数帧、PS 供帧、AD9361 控制及 u-blox 串口观测。北斗 B1I/D1 目前提供 MATLAB 参考模型，板端链路尚未实现。

- [开发计划](docs/superpowers/plans/2026-11-25-e200-gnss-development-plan.md)：13 项开发任务、阶段依赖、测试方法和验收条件。
- [架构基线草案](docs/superpowers/specs/2026-11-25-e200-gnss-design.md)：复用边界、PS/PL 分工、采样方案、时间模型与接口约定。
- [当前进度](docs/progress.md)：已完成项、证据与下一步。
- [前期准备](docs/preparation.md)：官方规范版本、DUT 接入资料、硬件采集模板及历史场景输入。
- [硬件与需求](docs/requirements.md)：用户已确认信息和待实物确认项。
- [构建说明](docs/build.md)：本地构建、MATLAB 测试与独立重建方法。
- [PS导航库接口](docs/ps-navigation.md)：SEM支持子集、周数/健康策略、页面库与量化回读。
- [E200 PS 供帧程序](docs/ps-runtime.md)：主机和 ARM 诊断入口、补帧及结束语义。
- [GPS1 软件参数协议](docs/ps-pl-abi.md)：帧布局、样本时序、消费和错误语义。
- [PS 定点误差预算](docs/ps-numeric-budget.md)：码/载波相位、步进及其变化率的对照。
- [PS场景与参数接口](docs/ps-scene.md)：RINEX、传播、固定通道、导航时标、符号事件和后续边界。
- [u-blox USB 串口监视器](docs/ublox-usb-serial-monitor.md)：在 Linux 主机直连串口，查看定位、卫星和原始 NMEA。
- [E316 u-blox 主机观测手册](docs/e316-host-gps-monitor.md)：通过 E316 观测、录制和回放接收数据。

本地生成物保存在 `build/`、`artifacts/` 和 `images/`。第三方参考实现的来源和许可见[参考审计](docs/reference-audit.md)。

算法仿真使用 `/opt/Polyspace/R2020b/bin/matlab`，基础模型不依赖额外工具箱。主机和 ARM 编译使用 CMake，全部源文件从本目录读取；MATLAB/Xilinx 编译器等工具仍使用本机安装。

```sh
make check-env
make test
make arm
make matlab
```

`make matlab` 会从项目内固定版本参考代码生成对照向量，无需联网。参考星历为 2022-01-01 的归档实验数据，仅用于指定历史历元测试，不是实时星历。

参考工程的固定C电文核心已用于生产PS语义页库，SEM读取结构经严格校验适配；三组数据的105页和65条量化回读通过独立MATLAB比较。复用记录及PS/PL适配路线见 [参考复用说明](docs/multi-sdr-reuse.md)。
