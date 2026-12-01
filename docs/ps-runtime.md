# E200 Linux PS 供帧程序

`gnss-ps` 是 E200 PS 的离线诊断程序。它跑与未来设备侧相同的参数生成、GPS1 编码及预取调度，目标接收端用软件验证替代。可执行文件只读取本地 RINEX，不打开 `/dev/mem`、GPIO、SPI 或 AD9361。

```sh
make test
make ps-verify
make arm
make ps-arm-static
```

`make test` 包含 1.005 秒的诊断回归，以及以 4 MHz 实跑软件队列的 405 ms 用例。后者覆盖普通帧与最后一帧拒收后的原样重试、跨 32 位绝对样本号、5 ms 末帧和静音 `DONE`。`make ps-verify` 独立运行 30 分钟历史场景，逐帧解码并检查 CRC、代次、通道映射、样本号连续及唯一结束标记；它按帧推进模拟消费，不逐样本跑 138 亿次。

在 E200 Linux 上验证时，优先使用 `make ps-arm-static` 生成的 `build/arm-ps-static/app/ps/gnss-ps`。它是 Release 静态 ARM 程序，无动态加载器依赖；仍须验证目标内核与 CPU。`make arm` 的动态构建位于 `build/arm/app/ps/gnss-ps`，当前 Vitis 工具链产物需要至少 `GLIBC_2.34`。将选用的程序与 `reference/gps-sdr-sim/brdc0010.22n` 放到设备的测试目录后执行：

```sh
./gnss-ps verify ./brdc0010.22n 1005
./gnss-ps verify ./brdc0010.22n
```

第一个命令应报告 11 帧；第二个应报告 18,000 帧、13,824,000,000 个样本和 1 个结束标记。程序使用 2022 年 1 月 1 日的固定历史历元、8 星仿真用例和 7.68 MHz 基带采样率。`duration_ms` 允许 `1..1800000`；当前 CLI 的 RINEX 输入用于这组历史回归，未接通通用场景配置。

`max_frame_us` 包含从本次服务开始或上一帧提交完成，到本帧生成、编码、软件解码与校验的时间。`max_refill_us` 包含一次完整服务，可能涵盖启动时装入 6 帧；`total_refill_ms` 是这些服务的累计时间。记录 ARM 上多次运行的最大值，并标注编译配置和设备负载。实际设备的轮询、传输、调度抖动及 PL 消费才决定真实队列余量。

`gnss_ps_stream` 由单个调用线程持有，借用 `gnss_scene`，复制帧长度、代次、样本起点、幅度和水位配置。启动时以 `pending=0` 服务一次以预填，再用最新的待消费帧数轮询。在 `pending <= low` 时最多补至 `high` 或场景结束。回调须整体接受字节及 `final` 标记，或整体拒绝；仅成功后推进游标。`GNSS_E_CAPACITY` 表示下游背压，下次符合水位的调用会重试该帧。其它错误交由上层处理。正常场景结束等于最后一帧排他样本，软件队列进入 `DONE` 并保持静音；无结束标记而耗尽则锁存欠载故障。

静态 ARM 版已在 E200 台架的 RAM 中运行，短测还用临时诊断将 PS 实际生成的帧送入 v2 邮箱校验。优化后，8 星 10.005 秒历史用例的单帧生成、编码和软件校验实测最大 29.1 ms。迁移到实时设备传输仍需队列快照、接受确认、结束标记的原子提交及设备停止握手。见 [实测及 PL 后续验收](e200-pl-bringup.md)。

v3 候选上可用 `gnss-ps run-v3 RINEX 10005` 跑相同历史场景的单星版本。程序独占 TX UIO；确认 `0xA2` 后清空会话，预填至 6 帧或场景结束，再 ARM。运行时约每 1 ms 检查水位，待消费降至 2 帧时补齐；终态核对 PL 提交数和最后样本。`SIGINT`、`SIGTERM` 和错误退出会尝试清空会话。已通过主机联仿和 E200 单星实板验收；v3 试跑后恢复了当时的 v2，台架后来已升级到 v4。`run-v3` 只用于加载了 v3 的板。详见 [ABI](ps-pl-abi.md#e200-v3-单星数字候选abi-0xa2) 和 [实板结果](e200-pl-bringup.md#v3-单星实板结果2026-11-26)。

v4 使用 `gnss-ps run-v4 RINEX duration_ms channels`，要求 `0xA3` 与实际场景通道数都匹配。支持 1–8 星，每星幅度固定为满幅的 0.1，避免八星相加时超出 SC16 范围。沿用 100 ms 参数窗和预填策略，结束时额外报告 `channels` 和 `clipped`。E200 台架 v4 SD 启动后已经通过 2/4/8 星短测。八星 30 分钟数字基线已在板上启动；`max_refill_ms` 是批次耗时，`min_pending` 含末帧排空，不能据此确定排空前队列余量。`make -C firmware fpga-v4-cosim` 可在本机运行 1、2、4、8 星联仿。

### v4 RAM 诊断与静态场景

用独立构建目录交叉编译诊断程序，保留写卡时已实测的 `build/arm-ps-static`：

```sh
cmake -S . -B build/arm-v4-closeout \
  -DCMAKE_TOOLCHAIN_FILE=cmake/arm-linux-gnueabihf.cmake \
  -DGNSS_TESTS=OFF -DGNSS_RADIO=OFF -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_EXE_LINKER_FLAGS=-static
cmake --build build/arm-v4-closeout --target gnss-ps -j4
```

- `gnss-ps validate-scene-v4 RINEX CONFIG` 在主机或板端严格读取配置并列出可用 PRN；不访问 UIO。配置示例是 [`scenarios/gps-v4-static.conf`](../scenarios/gps-v4-static.conf)，位置为静态 ECEF 米，时间为完整 GPST 周和周内秒。掩码 bit 0 对应 PRN 1。导航有效期、页面起点和闰秒字段必须显式给出。要求精确的通道数；数据不足时拒绝运行。当前仅支持 GPS RINEX2、模拟 dummy 历书和固定 7.68 MS/s。
- `gnss-ps run-scene-v4 RINEX CONFIG` 在通过场景校验后独占 v4 邮箱，并使用诊断统计；`run-v4-diag RINEX duration_ms channels` 使用原历史场景。单帧 p99.9 是按 1 ms 分桶的上界；`max_us` 是实测最大值。统计排除预填，重试不会重新生成已缓存的帧。`min_prefinal_pending` 只观察最后一帧入队前的等待队列，`NA` 表示无观测；等待帧数本身不是剩余毫秒数。
- `gnss-ps status-v4` 用同一邮箱锁读取状态。只在空闲和终态拼接 64 位样本号；活动状态下的 IQ 回读只作为有输出的证据。诊断会在 `CLEAR` 前记录终态 IQ，再核对会话回到空闲。
- `run-v4-starve` 故意在 6 帧后停止供帧；场景需长于 600 ms。`run-v4-crc` 故意损坏首帧 CRC，验证拒收不改变队列并使用原缓存重试。`tools/e200/board-v4-check.sh` 另测 `SIGKILL` 后由 PL 独立进入故障及新会话恢复。这些命令用于专用数字诊断，不应在别的会话之外并行打开同一邮箱。

## 导航 DAC 会话候选（2026-11-27）

`gnss-ps run-scene-v4-nav RINEX CONFIG` 专用于 shell `0x474e0002` 的 `v4-nav-loop`，与旧数字 `run-scene-v4` 分开。它在 PS 预填后建立 TX 会话，等待最终 IQ 被 DAC 消费后才 CLEAR；失败先撤销 TX ARM，再清源队列。专用 UIO overlay、状态位、构建与未验证边界见 [导航 TX 路径](e200-navigation-tx.md)。程序不初始化 AD9361，也不启用射频；主机/ARM 构建通过，板端尚未运行此入口。
