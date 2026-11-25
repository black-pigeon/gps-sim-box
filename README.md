# E200 GPS／北斗信号模拟器

项目根目录：`/home/wcc/vm_box/gps_sim/`。

Git 远程仓库：`https://github.com/black-pigeon/gps-sim-box.git`。当前仅纳入软件、算法模型、固件配置及对应文档/测试；FPGA 工程源码、板级约束和硬件生成物保留在本地，通过 `.gitignore` 排除。公开源码支持当前主机/ARM 控制库、导航库构建及 MATLAB 验证；完整 FPGA/固件重建尚未提供。

目标是在 E200 上由 Zynq PS 计算卫星和场景参数、PL 连续生成 GPS L1 C/A 与北斗 B1I/D1 信号，供 GNSS 模块传导式产线测试。

当前状态：已开始开发。目标硬件为 E200＋AD9361，被测模块为 u-blox MAX-M8Q。已建立本地 AD9361 控制库、主机/ARM 构建及 MATLAB GPS 参考模型，包含广播量化、LNAV 字校验、显式 SF4/5 页面输入的整帧/位流编排及信号时间查询；已有显式历书/UTC/电离层/健康配置正文编码，以及严格SEM读取和可交叉编译的PS C语义页库；尚缺完整C帧/位流、其余SF4页策略及场景调度、北斗实现、GNSS RTL和可下载固件。板卡版本、TX 路由和产测门限仍需实物确认。

当前专注 SDR 实现，先完成 GPS 算法/电文→PS 参数调度→PL 连续 IQ→AD9361 TX，再扩展北斗。MAX-M8Q 适配和接收机产测后置；当前以独立模型、RTL 对照、SDR 状态及频谱/IQ 测量验收，不依赖被测模块到位。

- [开发计划](docs/superpowers/plans/2026-11-25-e200-gnss-development-plan.md)：13 项开发任务、阶段依赖、测试方法和验收条件。
- [架构基线草案](docs/superpowers/specs/2026-11-25-e200-gnss-design.md)：复用边界、PS/PL 分工、采样方案、时间模型与接口约定。
- [当前进度](docs/progress.md)：已完成项、证据与下一步。
- [前期准备](docs/preparation.md)：官方规范版本、DUT 接入资料、硬件采集模板及历史场景输入。
- [硬件与需求](docs/requirements.md)：用户已确认信息和待实物确认项。
- [构建说明](docs/build.md)：本地构建、MATLAB 测试与独立重建方法。
- [PS导航库接口](docs/ps-navigation.md)：SEM支持子集、周数/健康策略、页面库与量化回读。

参考工程 `/home/wcc/vm_box/fpv_capture/` 保持只读。后续代码及仿真、构建、测试产物放在本项目；生成物使用独立的 build/、artifacts/ 目录。

算法仿真使用 `/opt/Polyspace/R2020b/bin/matlab`，基础模型不依赖额外工具箱。主机和 ARM 编译使用 CMake，全部源文件从本目录读取；MATLAB/Xilinx 编译器等工具仍使用本机安装。

```sh
make check-env
make test
make arm
make matlab
```

`make matlab` 会从项目内固定版本参考代码生成对照向量，无需联网。参考星历为 2022-01-01 的归档实验数据，仅用于指定历史历元测试，不是实时星历。

下一步补齐其余SF4页策略、PS完整帧/位流与场景时间调度，将导航位/码相位查询接入短 IQ 模型并形成多星场景，再推进 GPS 定点/PS参数协议/RTL；GPS SDR 链路通过后扩展北斗。当前没有连接硬件或发射的应用入口。

参考工程的固定C电文核心已用于生产PS语义页库，SEM读取结构经严格校验适配；三组数据的105页和65条量化回读通过独立MATLAB比较。复用记录及PS/PL适配路线见 [参考复用说明](docs/multi-sdr-reuse.md)。
