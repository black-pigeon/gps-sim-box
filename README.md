# E200 GPS／北斗信号模拟器

项目根目录：`/home/wcc/vm_box/gps_sim/`。

Git 远程仓库：`https://github.com/black-pigeon/gps-sim-box.git`。当前仅纳入软件、算法模型、固件配置及对应文档/测试；FPGA 工程源码、板级约束和硬件生成物保留在本地，通过 `.gitignore` 排除。公开源码支持当前主机/ARM 控制库、导航库构建及 MATLAB 验证；完整 FPGA/固件重建尚未提供。

目标是在 E200 上由 Zynq PS 计算卫星和场景参数、PL 连续生成 GPS L1 C/A 与北斗 B1I/D1 信号，供 GNSS 模块传导式产线测试。

当前状态：已建立 AD9361 控制库、主机/ARM 构建、MATLAB GPS 参考模型，以及 PS C 的 RINEX/SEM 读取、完整 LNAV、电文/轨道同源量化、固定多星场景和带样本编号的符号事件。离线参数链路已通过独立对照；定点/线格式、PS板端调度、连续多星IQ、北斗、GNSS RTL和可下载固件仍待实现。板卡版本和TX路由仍需实物确认。

当前专注 SDR 实现，先完成 GPS 算法/电文→PS 参数调度→PL 连续 IQ→AD9361 TX，再扩展北斗。MAX-M8Q 适配和接收机产测后置；当前以独立模型、RTL 对照、SDR 状态及频谱/IQ 测量验收，不依赖被测模块到位。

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

参考工程 `/home/wcc/vm_box/fpv_capture/` 保持只读。后续代码及仿真、构建、测试产物放在本项目；生成物使用独立的 build/、artifacts/ 目录。

算法仿真使用 `/opt/Polyspace/R2020b/bin/matlab`，基础模型不依赖额外工具箱。主机和 ARM 编译使用 CMake，全部源文件从本目录读取；MATLAB/Xilinx 编译器等工具仍使用本机安装。

```sh
make check-env
make test
make arm
make matlab
```

`make matlab` 会从项目内固定版本参考代码生成对照向量，无需联网。参考星历为 2022-01-01 的归档实验数据，仅用于指定历史历元测试，不是实时星历。

GPS 的场景、定点参数帧、软件队列及 PS 预取已接通。下一步在 E200 ARM 验证供帧性能，再实现单星到 8 星的 PL 链路。GPS SDR 链路通过后扩展北斗。当前没有连接硬件或发射的应用入口。

参考工程的固定C电文核心已用于生产PS语义页库，SEM读取结构经严格校验适配；三组数据的105页和65条量化回读通过独立MATLAB比较。复用记录及PS/PL适配路线见 [参考复用说明](docs/multi-sdr-reuse.md)。
