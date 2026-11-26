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

当前 ARM 结果是交叉构建证据。迁移到设备传输时，需另行定义队列快照、接受确认、结束标记的原子提交及设备停止握手；纯软件诊断不验证这些硬件行为。
