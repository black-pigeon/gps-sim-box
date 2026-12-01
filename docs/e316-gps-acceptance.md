# E316 GPS 实机验收

当前验收链路为 E200 的 AD9361 发射 → 屏蔽箱内天线 → E316 板载 u-blox GPS 模块 → `/dev/ttyPS1` 上的 `gpsd` → 主机 `gpspipe` 记录。三维定位、经纬度和参与解算的卫星均以这颗 u-blox 模块的输出为准。

2026-11-26：已通过 SSH 确认 E200 (`192.168.1.10`) 和 E316 (`192.168.2.1`) 在线。E200 当前运行 `e200-gnss-digital-v4`，FPGA Manager 为 `operating`，设备树保持 AD9361 禁用。E316 的 `gpsd` 3.25 在 `/dev/ttyPS1`（9600 8N1）识别到 u-blox（`SW 2.01 (75331), HW 00080000`）。测试初始 `TPV` 为 mode 0/1，无坐标；三条 `SKY` 报文均为 `nSat=0, uSat=0`。

初次采集时 `gpsmon /dev/ttyPS1` 和 `gpsd` 同时持有串口。复查时通过 `/proc` 确认只剩 `gpsd` 持有串口；一次 12 秒只读采集收到了 `VERSION`、`DEVICES`、`WATCH`，未见 `TPV` 或 `SKY`。实机时保留 `gpsd`，用 `gpspipe -w` 记录；需要界面时运行不带串口参数的 `gpsmon`，由它连接 `gpsd`。未停止用户进程，也未向串口写入测试 NMEA。


2026-11-27 继续核对：串口错误速率 57600 baud 的 4 秒原始采集无有效 UBX/NMEA；切到 9600 baud 后同样 4 秒收到 24 条校验通过的 UBX，包括 NAV-PVT、NAV-SAT、NAV-POSECEF、NAV-DOP、NAV-VELECEF 和 NAV-TIMEGPS。短时使用只读、固定速率的独立 `gpsd` 后连续取得每秒 `TPV mode=1` 和 `SKY`，试验结束已恢复系统原 GPS 服务。随后在默认 2947 端口重新采集也得到 `mode=1`、`nSat=0,uSat=0`，接收端观测通路恢复，但未定位。

证据分别为 `artifacts/e316-gps/uart-baud-compare.yapq2lee/`、`gpsd-fixed-baud.zk7k3l8p/`、`resume-state.uya1qrx6/`。当前系统时钟仍为 1970 年，未定位时 SKY 中的 1980 年时间不能作为实际场景历元。


当前 E316 的运行中服务已改为 `gpsd -n -b -p -s 9600 -f 8N1 -P /var/run/gpsd.pid /dev/ttyPS1`，读回进程 PID=20503、实际串口 9600 baud 且只有该进程占用。连续采集已收到 `mode=1`、`nSat=0,uSat=0`；当前没有定位。此改动只影响本次运行，未修改开机脚本或 GPS 模块配置；重启后恢复原开机服务。初次启动读 PID 文件遇到写入时序竞争，后续单独核对已确认上述进程，见 `artifacts/e316-gps/fixed-runtime.43ju2h7t/confirmed-process.log` 和 `runtime.log`。

本次离线复核使用工程已生成的八星 49 秒 IQ，经 GNSS-SDR 跟踪八颗星并独立解出三维位置，与 2022-01-01 回归场景的 ECEF `[6378137, 0, 0]` 相差 0.574 m。该文件属于历史场景；尚未验证 u-blox 对该历元的接受，也未证明 E200 能通过模拟链路送出该波形。E200 板上已通过的固定 IQ 数字回环与导航发射分开记录，见 [AD9361 交接](e200-ad9361-handoff.md)。

对同一份 376,320,000 对 SC16LE IQ 模拟 DAC 取高 12 位，再由 GNSS-SDR 回放：输入 I/Q 峰值为 25,980/25,824，量化误差 RMS 为 8.803 个 SC16 LSB，三维偏差仍为 0.574 m。这项对照仅覆盖数字量化；不覆盖采样节拍转换、模拟链路或接收机。

初次确认的接线为 **E200 TX → SMA 同轴 → E316 板载 GPS 输入**。尚未实测端口直流电压、核实隔直或固定衰减，也未校准 GPS 输入端的功率。E316 目前只识别到 u-blox 硬件和软件版本，不能套用此前 MAX-M8Q 的输入指标。保持 TX 关闭；先分开同轴测量 GPS 端是否有天线偏置，核实两端隔直条件，按实际模块限值配置并测量衰减。将 GPS 模块与发射端分离，先在 50 Ω 仪表端测模拟输出和停止后的残留，再接入完成校准的隔离传导台架。实测项目可记录在 `config/hardware-inventory.example.json` 的本地副本。

实机通过标准：用同一 E316 GPS 模块记录注入前与注入后的 `TPV`、`SKY`，在注入窗口内取得连续的 `TPV mode=3` 和与预设场景匹配的经纬度，并用采集时间、参与解算卫星及停止对照排除旧定位或环境信号。记录时区、场景历元、固件和 IQ 版本、板端启停时刻、坐标偏差与首定位耗时。离线 PVT 或串口报文回放均不能替代这项验收。

分别保留启动前、运行中和停止后三份原始 `gpspipe -w` JSONL。把实际场景的经纬度和解算时间窗传给检查器：

```sh
python3 tools/e316/check-gps-fix.py before.jsonl during.jsonl after.jsonl \
  --lat "$SCENE_LAT" --lon "$SCENE_LON" \
  --utc-from "$SCENE_UTC_START" --utc-until "$SCENE_UTC_END"
```

时间使用 ISO 8601 UTC（以 `Z` 结尾）；终点不包含在时间窗内。默认要求 `/dev/ttyPS1` 至少三个不同 UTC 历元的连续 `mode=3` 报告，相邻不超过 2 秒，水平误差不超过 30 m，前后均有无定位对照。检查器只校验 TPV；还需核对 `SKY`、台架采集时序和 TX 启停证据。

本机证据目录：

- `artifacts/e316-gps/baseline.klxmpJ/`：`e200.log`、`gpsd-recheck.jsonl`、`serial-owners.log`。
- `artifacts/e316-gps/current-state.g0nWhd/` 和 `artifacts/e316-gps/receiver-readonly.28xdaaqy/`：串口占用复查与只读采集。
- `artifacts/e316-gps/offline-reference.GulJhS/result.log`：重新运行 GNSS-SDR 后的八星跟踪、LNAV 和位置核对。
- `artifacts/e316-gps/dac12-offline.ofbUkC/{quantize.log,result.log}`：DAC 高 12 位离线量化和解算复核。
- `artifacts/e316-gps/acceptance-check.G37las/baseline-negative.log`：检查器拒绝实际无定位采集。


2026-11-27 E200 网络恢复后只读复查：E316 SSH 可达，boot ID 为 `04435c4f-1d6c-4531-a3de-510b4ec4f72f`，原 `gpsd -n -b -p -s 9600 -f 8N1` 进程仍在；`gpspipe -w -n 8` 收到 u-blox DEVICE、连续 TPV mode=1 和 SKY nSat=0/uSat=0。没有定位，也未修改接收机配置。证据 `artifacts/e316-gps/resume-network.ebxmjnc3/receiver.jsonl`。E200 的固定 `192.168.3.122/24` 与所交付数字 v4 SD 启动文件已核对，射频初始化仍未执行，物理衰减/隔直条件仍待确认。

2026-11-27，用户确认已改接 TX 终端负载，本轮 E316 与 E200 TX 分离。E200 完成 49 秒板端播放，记录见 `artifacts/e200-lvds/nav-rf.mvI7N5/board.log`。下一步在 50 Ω 仪表输入测量输出，再按实际隔直、衰减和输入电平接入 E316。

2026-11-27，E200 的 49 秒端接试验结束后，E316 经 `gpsd` 收到 12 条 `TPV mode=1` 和 12 条 `SKY nSat=0,uSat=0`。另外 29 条校验通过的 `UBX-NAV-TIMEGPS` 报告 GPS 周 2190、周数和周内秒有效。29 条 `UBX-NAV-PVT` 报告 2022-01-01、`fixType=0`、`gnssFixOK=0`、`numSV=0`。该日期与旧测试场景一致。本次采集在播放之后，时间来源待通过同步的启停对照确认。证据见 `artifacts/e316-gps/pre-injection.ptRzA2/`。

为下一轮准备了 2026-11-27 03:00:00 UTC 的 GPS 场景，保持预设坐标 `0°N, 0°E`。从 BKG RINEX 3.05 提取 GPS LNAV，转换为现有 PS 接受的 GPS RINEX 2.11。主机验证通过，选出 PRN 9、7、17、1、4、2、30、19。星历来源、转换脚本、场景、哈希和校验日志在 `artifacts/e316-gps/near-date.3yFuCw/`。该场景待传导播放及 E316 定位验收。

2026-11-27，用户确认当前为 E200 TX 到 E316 GPS 输入的 SMA 直连。MicroPhase 公开 E200 Rev 1.0 原理图第 12 页显示，TX1 的 `VCC3V3_TX_BIAS` 经滤波接到 SMA 侧信号线，公开图未画出串联隔直电容。E316 手册列出了 GPS 输入口，未给出端口偏置电压。现有候选固件将 `TX_AMP_EN` 拉低。进行传导注入前在两端之间串入支持 GPS L1 的 50 Ω SMA 隔直器，避免端口之间传递直流偏置。原理图和手册保存在 `artifacts/e316-gps/timed-baseline.6HR6Bn/`。

本次 E316 的 `gpspipe` 原始 JSONL 与同目录 `arrival.jsonl` 逐行对应，后者记录主机 UTC 和单调时钟。10 条 TPV 均为 `mode=1`，10 条 SKY 均为零卫星。E200 同期读回基线 shell `0x474e0001`。正式试验应记录同一主机时钟上的 E200 播放窗口，并保存各阶段的 TPV 和 SKY。

传导测试使用 `run-lvds-check.sh --nav-rf`。实际接入隔直传导链路时使用 `E200_NAV_RF_CONDUCTED=yes`，接终端负载时使用 `E200_LVDS_TX_TERMINATED=yes`。传导、端接、箱内天线三种条件互斥。`--nav-iq` 的数字回环仍使用终端负载。传导默认保留 AD9361 最大 TX 衰减 89.75 dB，每轮最长 60 s。功放状态取决于所用位流，不能用传导模式的标志推断功放已关闭。

只有移除发射天线、接好隔直器和固定衰减器，并按实际位流和功放状态校准 E316 输入电平后，才使用传导衰减覆盖。将确认的最小 TX1 衰减填入 `E200_NAV_RF_CONDUCTED_MIN_ATTEN_MDB`，将目标值填入 `E200_NAV_RF_ATTEN_MDB`。两值均为整数毫分贝，范围 `0` 至 `89750`，步进 `250`；目标值不得小于校准下限。例如，当前链路若校准到 60 dB，最小值填写 `60000`，目标填写 `71750` 或 `60000` 进行同链路对照。主机和板端均校验设置，板端在开播前核对 AD9361 回读，主机在收集日志后再次核对。衰减读回不是接收端功率测量；接线、固定衰减或功放状态变化后应重新校准。

`nav.log` 的 `E200 TX EVENT ARM_ACK` 与 `DRAINED` 记录实际板端确认时刻，采用与 `/proc/uptime` 相同的时钟。测试前后用主机单调时钟夹住对 E200 `/proc/uptime` 的 SSH 读数，同时核对 boot ID。用这两组读数约束时钟偏移后，可将播放时段对齐到 E316 `arrival.jsonl`。只在时间边界明确的区间判定定位。2026-11-27 六次板端读数所得偏移区间宽约 246 ms，样本保存在 `artifacts/e316-gps/clock-alignment.qesZdb/e200-clock-anchor.json`。ARM 和排空时间戳待传导实机日志验证。

2026-11-27，用户将 E200 和 E316 放入射频屏蔽箱，改用箱内天线链路。`v4-nav-pa` 位流只在导航会话运行时开启 E200 TX PA，排空、停止和故障退出时关断。首轮使用 AD9361 的最大 TX 衰减 89.75 dB。该方案通过导航会话仿真、主机 CTest、ARM 构建、Vivado 时序检查和 PA 管脚布线核对。候选产物与校验清单位于 `build/e200-nav-tx-shielded/`。

屏蔽箱台架用 `E200_NAV_RF_SHIELDED=yes` 选择此候选。早期因主机原 E200 网口 `eth4` 无载波，`192.168.3.122` 的 SSH 超时。同步采集脚本和链路诊断在 `artifacts/e316-gps/shielded-session.jdWsWS/`，本轮验收前已确认管理网口恢复。


2026-11-27 屏蔽箱实机通过 GPS L1 三维定位。采用历史回归星历和 90 秒静态场景，预设纬度 `0°`、经度 `0°`、椭球高 `0 m`，场景 UTC 从 `2021-12-31T23:59:42Z` 开始。E200 开启 TX PA，AD9361 读回 TX1 衰减 71.75 dB，按八星场景送出全部 691,200,000 对 IQ，削顶数为 0。

- E316 板载 u-blox 在 E200 启动播放后 18.764–19.013 秒给出首个三维定位。期间连续 72 条 `TPV mode=3`，时间为 `2022-01-01T00:00:00.339Z` 至 `2022-01-01T00:01:11Z`。最差水平误差 1.64 m，最大椭球高偏差 9.392 m，最多 8 颗卫星参与解算。
- 发射前 13 条 TPV 均无定位。排空后约 4 秒内接收机仍报告定位，从排空后 10 秒起的 34 条 TPV 全部回到 `mode=1`。板端确认 PA 使能位清零、TX LO 关闭、DAC 置零，随后恢复数字 v4 的空闲状态。
- 接收机原始 JSONL、主机到达时间、发射窗口、验收脚本输出和可重放场景在 `artifacts/e316-gps/shielded-history.D5HZsF/`。E200 的播放与恢复记录在 `artifacts/e200-lvds/nav-rf.8iFJ7c/board.log`。

同日测试了 `2026-11-27T03:00:00Z` 场景。TX1 衰减从 89.75 dB 按 6 dB 一档调到 71.75 dB，接收机最终跟踪到全部 8 颗场景卫星，峰值约 41 dB-Hz。120 秒播放内仍无定位。实机读到场景 GPS 周号 2446，记录的周内秒与场景不一致。对板端提交的同一批 49 秒 GPS1 帧做数字重放，GNSS-SDR 解出接近预设坐标的位置。此现象仍需定位原因。对应证据为 `artifacts/e316-gps/shielded-120s.OHCTbY/` 和 `artifacts/e316-gps/recent-offline.PLVDma/receiver.log`。

播放使用 `tools/e200/run-lvds-check.sh --nav-rf`。屏蔽箱模式可用 `E200_NAV_RF_ATTEN_MDB` 选择 `89750`、`83750`、`77750` 或 `71750`，默认 `89750`。初始化时两路均设为 89.75 dB，播放前按设置切换 TX1 并读回核对。屏蔽箱模式允许最长 120 秒，使用 `E200_NAV_RINEX` 和 `E200_NAV_CONFIG` 指定验收记录对应的星历与场景。

## E200 网页模式：E316 静态点和轨迹验收

接收机仍由 E316 的 `gpsd` 读取，数据不回传 E200 网页。主机采集一份连续的 `gpspipe -w` JSONL，覆盖发射前、整段播放和排空后至少 15 秒。每收到一行立即记下主机单调时钟；保存 TPV/SKY 原文，不把接收机的 GPS 时间或板端墙钟当作主机到达时间。台架的隔直和接收端输入电平先按上文核对。

为每轮建一个证据目录，保留以下文件：

| 文件 | 内容 |
|---|---|
| `request.txt` | 浏览器实际发出的 POST 正文。静态点为 `start,纬度,经度,椭球高,时长,衰减毫分贝`；轨迹为 `track,时长,衰减毫分贝,纬度,经度,椭球高,...`，须保存全部中间点。 |
| `accepted.json` / `final.json` | POST 接受回执与同一运行编号的最终 `GET /cgi-bin/tx` 回执。最终须确认 ARM、排空、清理及 TX1 衰减读回。 |
| `status-polls.jsonl` | 主机保存每次只读状态查询的发送／收毕单调时间和原始状态，作为 `window.json` 的依据。 |
| `receiver.jsonl` / `arrival.jsonl` | 原始接收报告及对应的 `{"line":1,"host_ns":...}` 时间记录；行号从 1 开始。 |
| `window.json` | 同一轮的 `run_id`、完成后的 `runner_status: 0`，以及主机单调时钟纳秒上下界 `start_min_ns`、`start_max_ns`（ARM）、`end_min_ns`、`end_max_ns`（排空）。 |

浏览器点击开始后，可另由主机对状态接口连续做只读 GET，并将每次 GET 发送前、收毕后的单调时间与原始回执一起保存。对同一运行编号，每个标志从 `false` 到 `true` 的下界取最后一次看到 `false` 的 GET 发送前时间，上界取首次看到 `true` 的 GET 收毕后时间。上下界都要实际观测，每对宽度不大于 1 秒；不能拿请求提交时间或设定时长代替。如果轮询错过某个转换，或期间设备重启，不用这份记录判通过。

从项目根目录启动只读采集；采集开始至少 10 秒后再从浏览器点击开始。示例 `ssh` 沿用操作者已有的 E316 登录方式和受信任主机密钥：

```sh
ssh root@192.168.2.1 'exec gpspipe -w --nobuffer --seconds 195' | \
  python3 tools/e316/observe-web-run.py record CAPTURE_DIR --seconds 200
# 将浏览器 Network 中实际的 POST 正文和接受响应保存为 request.txt、accepted.json。
python3 tools/e316/observe-web-run.py finalize CAPTURE_DIR
python3 tools/e316/check-gps-track.py CAPTURE_DIR
```

采集工具不发送任何 POST，`finalize` 不连接设备。不能从台架观测到 ARM/排空、或 E316 只有 `VERSION/DEVICES/WATCH` 而没有 `/dev/ttyPS1` 的 TPV 时，先修复相应的采集链路，不据此判通过。

工具按 `request.txt` 区分静态点和轨迹，两种模式均校验当前网页的 **2022-01-01 00:13:42 UTC** 场景时间、对应运行的 ARM／排空窗口和发射前后无定位报告。默认水平误差门限为 30 米。静态点须在窗口内有至少三个连续、不同 GNSS 历元的三维定位。轨迹每段两端的水平距离须超过 120 米，且定位须覆盖起点停留、各段运动中部和终点停留，起终点各至少三个连续定位。原始 SKY 留存供复查。手动停止另做一轮，提前停止不能替代完整静态点或轨迹验收。离线合成日志通过不等于实机通过。

### 2026-11-28 网页轨迹的独立软件接收复核（未发射）

用网页实际调用的轨迹场景函数和相同的星历、通道幅度、100 ms GPS1 帧，生成 75 秒的三点直角轨迹：`(0°, 0°) → (0°, 0.00162°) → (0.00162°, 0.00162°)`，椭球高 0 m。用项目的整数参考渲染器将帧转换为 7.68 MS/s 数字 IQ，再由独立的 GNSS-SDR 0.0.16 文件输入解算。以 200 ms 输出节拍，连续得到 163 个位置，覆盖场景第 42.2–74.6 秒的起点停留、两段移动、转弯和终点停留；相对按时间计算的预设位置，最差水平误差 1.596 m。GPS1 文件 SHA-256 为 `f132ba5fac0ca3fc714207c2cfdd8abc0c89127e33a52f57f7b2de8cb719e203`。

这只证明这一条路线的数字场景可独立解算；不包含 E200 的模拟输出、当前 SMA 链路或 E316 的实机解算。首定位距 45 秒起点停留结束仅 2.8 秒；实机必须记录首定位，不能按此软件接收速度假定 u-blox 能在移动前给出三个不同历元的定位，也不应仅凭轨迹后段跟踪成功放宽首段验收。

### 2026-11-28 网页静态点的独立软件接收复核（未发射）

用网页静态发射路径调用的场景函数生成 60 秒静态点：北纬 `31.23°`、东经 `121.47°`、WGS‑84 椭球高 `12 m`。场景从 `2022-01-01T00:13:42Z` 起，使用 8 个通道。和轨迹复核一样，先将全部 GPS1 帧离线渲染为数字 IQ，再由 GNSS-SDR 0.0.16 解算。接收机在场景第 43–59 秒给出 17 个连续的 1 Hz 位置；最大水平误差 1.167 m，最大三维 ECEF 偏差 2.949 m。GPS1 文件 SHA-256 为 `7375472106d6d91fa20e001f3c9ce140f7fe081ae1cc8ced6e86568649da5896`。

这是本版网页静态信号的独立数字证据，不是 E200 实发或 E316 u-blox 的验收结果。当前台架的静态点和轨迹仍各需一次完整的网页实发与同步接收证据。

### 2026-11-29 网页状态响应复核（未发射）

同步基线在板端未启用发射时连续记录约 15 秒：75 次 E200 状态查询均为 `idle`、`link_enabled=false`、`armed=false`；E316 的 14 个不同接收历元均未定位，14 条 SKY 均有 `uSat=0`。

同一版网页在内置浏览器曾显示“当前没有可用的导航 TX 服务”：浏览器收到 HTTP 200 后，未带明确长度的 JSON 响应体一直等到 4 秒超时；同板返回明确 `Content-Length` 的只读对照在 22 ms 内返回完整响应。两个 CGI 现统一返回按实际字节计算的 `Content-Length` 和 `Connection: close`；原浏览器控制页已读到“空闲，未启动发射。链路尚未启用，不能发射。”发射锁定及射频配置未改。

运行中的 E200 和 SD 启动 `rootfs.cpio.gz` 均已更新两个 CGI；归档逐项比较只变化这两个文件，启动分区回读确认 `BOOT.BIN`、位流、内核、DTB 和 `uEnv.txt` 的哈希未变，保留 `rootfs-http-before.cpio.gz` 以便回滚。本次未重启。更新后再次读回 FPGA `IDLE`、导航状态 `0x4E540040`，链路未启用。主机两个 CGI 的 11 项回归以及 E316 采集/验收工具的 30 项回归通过。实机发射与解算仍待验收。

同日 E200 已从该 SD 卡重启，两个 CGI 的二进制哈希和 HTTP 响应长度均与更新版一致。新浏览器标签页实测可以从离线地图连续点击并添加三个有序点，发射键仍禁用。重启清除了时钟 DAC 已写标志，使用现有主机工具重新校准后 `reference_valid=true`、`ready=true`，最终快照误差 +5 ppb。FPGA 保持 `IDLE`；同步空闲对照记录 34 次板端状态、12 条 E316 `TPV mode=1` 和 6 条 `SKY uSat=0`。未发送启动或停止请求。

2026-11-29，复放 E316 的五轮真实 GPSD 记录：两个地点、两种开播档，以及悉尼 69 dB 原档。140 个稳态历元中 280 条单独的 DOP 更新都保留了同历元卫星明细及 8 颗参与解算卫星；原始 UBX 的 `NAV-SOL.numSV` 与卫星 `used` 数一致。只更新 `TPV`、`SKY` 不完整或已过期时应分别显示各自状态，不把不存在的计数解释成没有卫星。见 `artifacts/e316-gps/channel-eval.swUTOt/monitor-replay-verified.json`，发射和接收问题分层记录见 [61.44 MSPS 定位基线](e200-gps-6144-validation.md)。
