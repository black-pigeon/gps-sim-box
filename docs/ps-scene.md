# PS GPS 场景与参数接口

本阶段提供 `app/gnss` 的纯 C11 软件计算链路，CMake 目标为 `gnss-navigation`。在主机运行和 ARM 交叉编译时使用相同源码；需要标准 C 运行库和 libm。这里的参数输出是浮点逻辑接口，尚未冻结 PL 寄存器、定点格式或线上字节布局。

## 从文件到每星参数

1. `gnss_rinex_read` 读取本地 GPS RINEX2；`gnss_sem_read` 可读取独立 SEM 历书。二者用途不同，不能由广播星历自动补出全部历书和健康配置。
2. 显式准备 `gnss_iono_utc`、未来闰秒与适用区间，调用 `gnss_nav_build_pages`。仅用于仿真的保留页、NMCT 不可用页及特殊消息由 `gnss_nav_complete_simulation_pages` 补齐。
3. `gnss_scene_open` 选择固定 GPS 通道，内部量化星历并建立覆盖整个场景的完整 LNAV 流。导航编码和轨道传播使用同一量化回读。
4. `gnss_scene_epoch_at` 按输出样本号查询接收历元及所有通道的传播、码/载波参数。`gnss_scene_symbol_events` 生成每星独立的导航位事件。
5. `gnss_scene_free` 释放场景；`gnss_rinex_free` 释放读入表。场景拥有独立的星历/电文副本，打开成功后可以释放输入表。

所有公共操作返回错误码，失败不修改数据输出；可选 `gnss_error` 包含错误消息和文件行号。`error` 不属于保持不变的数据输出。成功重新赋值已占用的表/场景前，调用者须先释放旧对象。不得混叠不同类型的输入与输出。

## 数据与时间约束

公开头文件：`gnss_navigation.h`、`gnss_ephemeris.h`、`gnss_lnav.h`、`gnss_orbit.h`、`gnss_scene.h`。

| 项目 | 当前约定 |
| --- | --- |
| 时间 | 归一化完整 GPST；周0..1000000，周内秒 `[0,604800)`；场景不读取墙钟 |
| RINEX | GPS-only 2.x；文件类型、首行标签、重复版本、保留前缀、数值、日期及截断校验；可选头字段用位掩码声明存在 |
| 星历 | 最近舍入/半LSB远离零；21个连续字段广播量化；CEI、IODE/IODC、URA、L2与物理范围检查 |
| 有效年龄 | 与 TOE/TOC 的真实绝对时间差不超过7200 s，不能按周内秒取模重用旧记录 |
| 传播 | 广播轨道/解析速度/钟差与钟漂；迭代光行时、地球自转；距离率用正负0.01 s差分 |
| 单位 | 米、秒、弧度、Hz；距离增加时载波多普勒为负；L1 TGD 在钟差中扣一次 |
| 范围 | 当前仅 GPS L1 C/A、真空、恒定ECEF速度；无大气、接收机钟差、天线或线缆模型 |

`gnss_satellite_state_at` 和 `gnss_range_at` 校验输入但按输入精度传播，不隐式替调用者量化；场景 API 明确先量化后传播。

## 固定场景

`gnss_scene_config` 显式给出起点、时长、采样率、ECEF位置/速度、PRN允许掩码、最大通道数、仰角门限，以及导航页相位参考历元/页号和 LNAV 状态选项。

- 时长1..3600000 ms，采样率1000..100000000 Hz，总样本数必须为整数；最多8通道。
- 起始ECEF半径1e6..1e8 m，速度不超过1000 m/s。当前是有限运动包络，不能据此宣称支持任意高动态轨迹。
- 先对每PRN筛选健康、可量化且覆盖整个场景和所需导航窗口的记录，再选离场景起点最近的量化TOE；年龄相等保留文件中第一条。随后应用初始WGS84仰角门限，按仰角降序选星，精确相等按PRN升序。
- 通道及星历在整个场景保持固定；没有自动星历切换或进出星。输入不足返回错误。
- 导航起点为该星初始信号时间之前的30秒边界。页相位从显式 `navigation_epoch/first_page` 延续，跨周不重置。
- `gnss_scene_info` 返回实际通道、量化星历、初始仰角、总样本数及每星导航起止/首个页号，便于结果追溯。
- 场景覆盖样本 `[0,sample_count)`，末尾排他；可查询最后一个样本，不能查询 `sample_count`。

## 每星输出与符号事件

`gnss_scene_epoch_at` 返回共同接收时间和每星不同的卫星信号时间、几何距离/伪距、距离率、多普勒、码速率、导航位/符号、相对导航起点的码周期及码相位。

`carrier_phase_cycles = frac(-pseudorange/lambda_L1)` 是该时刻的浮点诊断真值。后续 PL 的 INIT 可使用量化后的初始相位；UPDATE 必须通过步进/导数连续演进，不能每100 ms把这个浮点相位重新装载到 NCO。定点近似误差和更新周期尚需单独验证。

符号接口接受任意 `[first,first+samples)` 区间，一次不超过10秒。首事件表示 `first` 样本的当前状态；随后输出每一个20 ms导航位边界，即使相邻符号相同也输出。边界通过实际非线性传播计算和整数样本二分定位，不把不同卫星的事件统一套在接收端20 ms栅格上。

分块拼接时，下一块首项是状态快照：若其位索引等于前块最后位索引，丢弃该快照；若刚好进入新位则保留。容量不足不写部分事件，`count` 也不改变。实现为离线正确性基线，逐事件二分重算轨道的性能尚未在 Cortex-A9 上测量。

## 离线验证入口

```sh
make test
make reference
make matlab
make arm
```

`make reference` 构建 `build/reference/export-ps-scene`，调用方式：

```sh
build/reference/export-ps-scene reference/gps-sdr-sim/brdc0010.22n > build/reference/ps-scene-raw.json
```

这个适配器导出固定历史测试用例：静态30分钟、匀速60秒、合成跨周60秒。跨周用例显式移植记录的TOE/TOC用于时间边界回归，不是实际广播情景。它使用显式空历书及缺失SV健康63策略，独立SEM读取另有测试；不是任意场景JSON加载器或发射程序。

主机测试遍历静态场景全部18000个100 ms历元；独立 MATLAB 对照选星、量化星历、每10秒/5秒及最后样本的通道参数，并逐项验证导出事件和前一个样本，检查首个有效样本。输出在 `build/reference/ps-scene.json`，结果并入 `artifacts/m1/gps-navigation-comparison.json:ps_scene`。这些证据验证参数和事件，不等于已生成连续多星IQ。

## 后续 PS 工作与 PL 入口

先完成 GPS 定点误差预算、数值格式和有版本的线格式；增加 CRC、长度、generation、apply_sample、INIT/UPDATE、队列模型及错误注入。之后实现 PS 调度/预取与设备访问、ARM板端性能和持续运行验证。上述约束稳定后再实现 PL 时间基准、参数队列及单星NCO/PRN/符号消费，扩到8星。

当前没有 GNSS RTL、MMIO驱动、RF发射程序或可下载固件；北斗仍待独立实现。
