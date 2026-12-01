# 构建与验证

在 `/home/wcc/vm_box/gps_sim` 下执行。默认 `make` 仅显示帮助，不编译镜像、不访问硬件。

Git 仓库暂不提供 `fpga/`、`hardware/` 和 `reference/e200-board/`。这三处保留在本地并被忽略，公开依赖清单不引用其中的文件；以下软件/模型命令可以在只包含 Git 可提交文件的源码副本中执行。

```sh
make check-env       # 实际探测本机工具并写 artifacts/m0/environment.json
make verify-sources  # 核对导入文件 SHA256
make test            # 主机编译和 CTest/Python 测试
make arm             # ARM 控制库及导航库交叉编译
make matlab          # 独立参考向量 + MATLAB 全部当前 GPS 基础测试
```

当前 `make arm` 生成 `build/arm/app/libgnss-ad9361.a` 和 `build/arm/app/gnss/libgnss-navigation.a`。两者为静态库。ARM 交叉编译不代表已在板端执行或测量耗时。E200 当前默认静态地址为 `192.168.3.122/24`，带 SSH 的已验收 v4 台架镜像使用 `make -C firmware sd-v4-lab-image` 重新打包，SD 由用户手动更新。独立板级固件使用 `make -C firmware sd` 构建，见 [E200 固件说明](../firmware/README.md)；不能使用原 FPV XSA 或 bitstream。

`make test` 覆盖严格文件解析、电文及传播、GPS1 定点与字节协议、短场景 PS 供帧和错误注入。`make ps-verify` 单独运行 30 分钟的逐帧诊断。`make arm` 同时产出 ARM hard-float 可执行文件 `build/arm/app/ps/gnss-ps`。板端手工诊断步骤与计时边界见 [PS 供帧程序](ps-runtime.md)。

当前 `synth_float` 是单星、短段、未滤波数学原语，导航符号由调用方提供。整数 Hz 自动约分为精确采样率比；非整数 Hz 必须显式提供 `code_rate_ratio`／`carrier_rate_ratio=[整数分子 整数分母]`，并与 Hz 字段一致。模型对绝对样本编号乘约分后分子的结果施加 `2^52` 上限；超限报错，不代表已实现长期运行的定点 NCO。未来场景调度与定点模型另行实现。

`make reference` 编译项目内的 MIT GPS-SDR-SIM 测试适配器，在 `build/reference/gps-reference.json` 输出 32 个完整 C/A 码、96 个卫星状态、232 个 LNAV 字、一组 SF1–3 字段布局和50个SF4/5合成子帧字链。字段布局测试不把参考程序的截断量化、硬编码状态或原有 SF4/5 正文作为规范真值；新增合成子帧使用独立C字校验器验证编排，不证明正文语义有效。适配器从不进入固件。`make matlab` 自动调用这个步骤，支持新拷贝工程离线执行。

全部 GPS 测试通过后输出 `artifacts/m1/gps-model-comparison.json` 和 `artifacts/m1/gps-navigation-comparison.json`，后者记录量化差值、独立向量数、子帧范围、非法/合法组合数、完整帧/页循环/信号时间查询测试、MATLAB 版本和参考数据哈希。旧报告不能替代本次命令退出成功。LNAV API、显式状态选项及尚缺能力见 `docs/gps-reference-contract.md`。

MATLAB R2020b 路径可通过 `make MATLAB=/absolute/path/to/matlab matlab` 替换。环境检查也使用同一变量。当前模型使用基础 MATLAB 数学功能，不依赖 GNSS 高版本示例、Communications 或 Fixed-Point 函数。

默认 ARM 工具链为 Vitis 2022.2 的 `arm-linux-gnueabihf-`，可显式指定：

```sh
cmake -S . -B build/arm-custom \
  -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake \
  -DGNSS_ARM_PREFIX=/path/to/bin/arm-linux-gnueabihf- \
  -DGNSS_TESTS=OFF
cmake --build build/arm-custom -j4
```

生成目录：

| 路径 | 内容 |
| --- | --- |
| `build/host` | 主机构建及测试二进制 |
| `build/arm` | ARM 目标静态库和对象 |
| `build/reference` | 独立对照程序和生成向量 |
| `build/matlab-tests` | 无效文件测试的临时输入 |
| `artifacts/m0` | 环境、独立构建日志和结果 |
| `artifacts/m1` | MATLAB 数值比较结果 |

这些生成物已从 Git 忽略；算法、小型测试输入、许可证和来源清单保留在源码树。固件上游源码按锁文件准备到项目自己的 `firmware/` 子目录，不借用 `fpv_capture/firmware/` 的工作树。

`make reference` 同时直接编译multi-sdr-gps-sim的未修改C电文核心，输出 `build/reference/multi-nav-reference.json`（32个历书页+3个UTC/健康页和来源提交）。该固定子集在 `reference/multi-sdr-gps-sim-core/`，构建不读取用户的可变 `reference/multi-sdr-gps-sim/` checkout。原离线适配器的C头文件继承上游`curl/curl.h`依赖，主机需安装libcurl开发头文件；适配器不链接curl、不下载或访问硬件。

生产 `gnss-navigation` 的类型适配层隔离curl头依赖，ARM构建不需要libcurl。`make reference` 另调用生产库生成 `build/reference/ps-navigation.json`，记录完整/稀疏合成和归档SEM三组数据、生产源码与fixture哈希。`make matlab` 用独立MATLAB编码器核对105页和65条量化回读；导航报告包含 `rinex_header`、`semantic_pages` 和 `ps_navigation`。C生产输出与原C参考共享核心，不能彼此当成独立真值。

PS完整软件增量另导出 `ps-lnav.json`、`ps-orbit.json`、`ps-scene.json`。导航报告中的 `ps_lnav`、`ps_orbit`、`ps_scene` 分别记录5350字/50页面、422条记录/96状态/32组传播、3场景/1656通道历元/1224符号事件对照。场景导出是固定历史回归适配器，参数与调用方式见 `ps-scene.md`；不接受通用场景JSON，不包含设备访问。
