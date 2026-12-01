# E316 u-blox 主机观测手册

在运行 `gps_sim` 的 Linux 桌面上，日常观测用独立窗口，不需要浏览器或 8090 端口。

```bash
python3 /home/wcc/vm_box/gps_sim/tools/e316/gps-desktop.py
```

默认尝试用 SSH 密钥连接 `root@192.168.2.1`，读取 `/dev/ttyPS1`。如果板卡使用密码，在窗口输入 SSH 密码，点击「连接」。程序只在窗口运行期间保留密码，供自动重连使用。Ubuntu/Debian 主机如果缺少依赖，可运行 `sudo apt install python3-tk openssh-client sshpass`，其中 `sshpass` 只用于密码登录。若提示主机身份无法验证，先从可信渠道核对 E316 指纹，再在终端完成首次 SSH 连接。桌面程序会使用已核验的主机记录。

窗口分别显示连接和定位状态。即使没有定位，也能看到实时卫星和 C/N₀；只有收到带经纬度的有效 2D 或 3D 定位时才显示坐标。3D 定位可显示接收机报告的椭球高、海拔和误差估计。GPS 报告时间和主机收包时间分开显示。

SSH 断开或连续约 12 秒没有有效的 TPV/SKY 报文时，窗口会重新连接。两类报告各自超过 5 秒未更新时，对应的坐标或卫星信息会清空。只要有一类报告仍在更新，连接保持，窗口会指出另一类报告缺失。E316 重启后，等「实时接收」恢复即可；只有 SSH 认证失败或板卡主机密钥变化等问题需要手动处理。

## 终端检查和旧网页入口

数据从 E316 的 u-blox 串口 `/dev/ttyPS1` 进入板上的 `gpsd`，再由板上的 `gpspipe` 经 SSH 送到主机。桌面、网页和终端查看用的是同一条接收链路。E200 停发时，看到实时的「未定位」是正常的观测起点。

在 **Linux 主机**打开终端，先读 6 秒，确认能看到 `TPV` 或 `SKY` 报文。

```bash
cd /home/wcc/vm_box/gps_sim
ssh -S none -o ConnectTimeout=5 root@192.168.2.1 \
  'gpspipe -w --nobuffer --seconds 6 127.0.0.1:2947:/dev/ttyPS1'
```

`192.168.2.1` 是当前 E316 的 USB 网口地址。SSH 要求密码时，在终端提示处输入板卡密码。命令中的 `127.0.0.1:2947` 是 **E316 板内**的 `gpsd` 地址。

如需使用原来的网页监视器，可在同一终端运行下面的命令。桌面监视器不需要这一步。

```bash
ssh -S none -o ConnectTimeout=5 -o ServerAliveInterval=10 -o ServerAliveCountMax=3 \
  root@192.168.2.1 \
  'exec gpspipe -w --nobuffer 127.0.0.1:2947:/dev/ttyPS1' \
  | python3 -u tools/e316/gps-monitor.py --port 8090
```

在同一台主机的浏览器打开 `http://127.0.0.1:8090/`，保持上述终端运行。按 `Ctrl+C` 可结束这次监视。主机只需 Python 3、SSH 客户端和浏览器，`gpspipe` 在 E316 上运行。

`-S none` 让每次启动都建立自己的 SSH 连接。两个 `ServerAlive` 参数让无响应的 SSH 会话约 30 秒后退出；E316 重启后，需要重新执行启动命令。

如果用另一台电脑的浏览器，在那台电脑上执行 `ssh -N -L 8090:127.0.0.1:8090 wcc@<Linux主机IP>`，然后打开同一个本机地址。把 `<Linux主机IP>` 替换成你能 SSH 访问的主机地址。

## 怎么看定位结果

| 看哪里 | 怎么判断 |
| --- | --- |
| 页面顶部「实时接收」 | 主机正在收到报文。终端 API 里对应 `stream: "live"`，单独检查 `tpv_stale` 和 `sky_stale` 可以判断两类数据是否各自新鲜。 |
| 定位状态和经纬度 | `TPV mode=1` 是未定位，`mode=2` 是 2D，`mode=3` 是 3D。确认是有效的场景定位时，查看实时 `mode=3`、经纬度以及椭球高 `altHAE`，对照 E200 本轮设定。 |
| 卫星信号与参与解算 | `SKY` 的 `nSat` 是报告的卫星数，`uSat` 是参与解算的卫星数。卫星表里的 `ss` 是 C/N₀，单位为 dB‑Hz，`used=true` 表示该条卫星记录被用于解算。若 C/N₀ 已有读数但 `uSat=0` 且 `mode=1`，当前仍未出解。 |
| 时间 | `received_at` 是主机收到最新报文的时间，`age_s` 是距现在的秒数。`TPV.time` 是接收机报告的 UTC，模拟历史场景时可能显示 2022 年。测首解时间时，用同一主机时钟记录发射进入已启动状态和首次有效定位到达的时刻。 |

如果要在终端看当前网页读到的内容，另开一个终端执行下面的命令。它会输出一次快照。

```bash
curl -fsS http://127.0.0.1:8090/api/status | python3 -m json.tool
```

## 保存一轮数据，再用网页回放

开一个主机终端，先开始录制，再在屏蔽台架上操作 E200。把 `180` 改成能覆盖发射前、发射中和发射后的秒数。

```bash
cd /home/wcc/vm_box/gps_sim
mkdir -p artifacts/e316-gps
out=$(mktemp -d artifacts/e316-gps/manual.XXXXXX)
printf '保存目录 %s\n' "$out"
ssh -o ConnectTimeout=5 root@192.168.2.1 \
  'gpspipe -w --nobuffer --seconds 180 127.0.0.1:2947:/dev/ttyPS1' \
  | tee "$out/receiver.jsonl"
```

`receiver.jsonl` 是 E316 输出的逐行 JSON。在同一个终端运行下列命令，然后打开 `http://127.0.0.1:8091/`。页面会标明「离线回放」，实时监视仍使用 8090。新开终端时，把 `$out/receiver.jsonl` 换成刚才打印的目录中的文件路径。

```bash
python3 -u tools/e316/gps-monitor.py --replay "$out/receiver.jsonl" --port 8091
```

如果还要分析星历或用原始报文复核定位，在发射前另开终端运行下列命令，文件会保存在主机。将保存目录与同一轮测试的 JSONL 一起记下。`--raw` 透传接收机字节流，当前 E316 可从中解析 UBX 帧，流里也可能有 NMEA 文本。

```bash
cd /home/wcc/vm_box/gps_sim
mkdir -p artifacts/e316-gps
raw_out=$(mktemp -d artifacts/e316-gps/manual-raw.XXXXXX)
printf '原始数据目录 %s\n' "$raw_out"
ssh -o ConnectTimeout=5 root@192.168.2.1 \
  'gpspipe --raw --nobuffer --seconds 180 127.0.0.1:2947:/dev/ttyPS1' \
  > "$raw_out/receiver.ubx"
```

如果需要对照首解时间，可用项目里的同步观测工具记录 E200 状态轮询和 E316 报文到达时间。工具通过 HTTP GET 轮询 E200，发射由你在 E200 网页操作。[E200 和 E316 同步观测工具](../tools/e316/observe-web-run.py)

## 断电后或页面无数据时怎么查

主机超过 **5 秒**没收到新的定位报文 `TPV` 或卫星报文 `SKY` 时，会分别将对应的数据显示为过期；两类都没有新报文时，顶部显示「接收机数据已过期」。SSH 输入结束后，顶部改为「数据流已断开」。这两个提示都不依赖接收机报告的 GPS 时间。例如，模拟 2022 年的场景时，新收到的报文仍是实时数据。

E316 断电、重启或 USB 网络中断会让原 SSH 会话失效。主机上的 Python 网页进程可能继续运行，所以刷新浏览器仍会看到原来的最后收包时间。2026-11-30 的这次故障就是这种情况：网页停在北京时间 16:38:20，新建 SSH 会话后恢复逐秒收包。

1. 在主机执行 `curl --noproxy '*' -fsS http://127.0.0.1:8090/api/status | python3 -m json.tool`。看 `stream`、`age_s`、`tpv_stale` 和 `sky_stale`。`stream: "live"`、两类 `stale` 都为 `false`，且 `received_at` 持续更新，说明观测链路正常。
2. 有过期或断流时，运行「启动监视器」里的 **6 秒 SSH 短读命令**。等到看到 `TPV` 或 `SKY` 再重开网页服务。只有 `VERSION`、`DEVICES`、`WATCH` 说明连到了 gpsd，但还没收到接收机报文。
3. 回到运行旧监视器的终端按 `Ctrl+C`。若旧进程在后台，先用 `ss -ltnp 'sport = :8090'` 确认占用 8090 的 PID，再用 `ps -p PID -o args=` 确认它是 `gps-monitor.py --port 8090`。把 `PID` 换成实际进程号，运行 `kill -TERM PID`，然后执行「启动监视器」里的长连接命令。
4. 打开原监视地址，确认最新收包时间重新前进。显示「实时接收」和「未定位」可以同时成立；此时按下面的步骤检查定位，主机侧无需再次重启。

| 现象 | 操作 |
| --- | --- |
| `Connection timed out` | 在主机执行 `ip route get 192.168.2.1`，检查是否走 E316 对应的 USB 网卡，然后确认板卡已启动、USB 线连接正常。 |
| `REMOTE HOST IDENTIFICATION HAS CHANGED` | 这次台架断电后曾出现这个提示。先核对 E316 的直连 USB 设备身份和新指纹，可通过可信的板卡控制台核对指纹。确认是同一块板并确认新指纹后，用 `ssh-keygen -R 192.168.2.1` 清理主机记录，再连接并核对提示的指纹。 |
| 8090 提示 `Address already in use` | 先打开已有页面，或用 `ss -ltnp 'sport = :8090'` 检查占用者。也可把启动命令和网页地址同时换为 8091。 |
| SSH 正常，只收到 `VERSION`、`DEVICES`、`WATCH` | 这些是 `gpsd` 的连接和设备信息。等几秒再观察 `TPV` 和 `SKY`，也可以在主机执行 `ssh root@192.168.2.1 'ps \| grep "[g]psd"'` 查看服务是否运行。观测时通过 `gpsd` 读取串口数据。 |

## 有信号但未定位时怎么查

先确认数据是实时的，再一起看 `TPV.mode`、`SKY.uSat` 和逐星 C/N₀。C/N₀ 反映接收机对该卫星信号的估计；即使有 46 dB‑Hz，也还要看接收机是否锁定信号、拿到可用星历以及实际用它解算。进一步检查时，按上面的步骤保存原始 UBX，查看 `NAV-SAT` 中的 `qualityInd`（3 表示检测到信号但不可用，4 及以上表示码锁定且时间同步）、`ephAvail`（星历可用）和 `svUsed`（参与解算），并用 `NAV-PVT` 核对 `fixType` 和 `gnssFixOK`。字段定义见 u-blox M8 协议说明 UBX-13003221 R28 的 `UBX-NAV-SAT`。

如果 u-blox 报 `azim=0, elev=-91`，gpsd 会保留 `az=0` 并省略超出范围的仰角。监视器将这种组合的两个角都显示为 `—`，真实的正北 `0°`（同时有有效仰角）照常显示。C/N₀ 和参与解算标记仍来自接收机。

2026-11-30 的一次实测：E200 使用历史星历、55 dB 衰减，持续发射场景为纬度 −45°、经度 30°、椭球高 20 m。18 个 `NAV-SAT` 历元中，多颗星报告约 46 dB‑Hz，但每个历元只有 PRN 26 达到码锁定或更高状态，没有 GPS 卫星标为星历可用或参与解算。`NAV-PVT` 一直未定位。已确认卡在接收机获得足够锁定且有星历的卫星之前，单凭这段数据还无法判断是发射波形、场景还是接收机状态造成的。

此前旧固件在纬度 −30°、经度 30°、椭球高 20 m，使用同一份历史星历和 55 dB 衰减，首次有效 3D 定位在 18.15–18.38 秒之间。新版未定位的记录使用的是 −45° 场景，不能用这两次记录单独归因。两份固件启动配置指向同一个 FPGA 位流；拆包对比确认旧星历和射频启动脚本未变，但新版替换了 PS 端 `e200-lvds-check`、网页监督器及相关组件。板端回读的 PS 程序哈希与新版镜像一致。

先前的离线检查只对比了**同一个新版 PS 程序**在定时和持续模式下各场景前 120 秒的参数帧。检查未覆盖结束标记、上板供帧节奏、射频输出和接收机解码，也不能证明新版与旧版等效。发射期间留存的 18 个 `NAV-TIMEGPS` 历元里，GPS 周号均为 2190，`iTOW` 逐秒递增。这段记录没有看到时间回跳，不能用它排除采样窗口之外的异常，也不能从未定位时的网页时间推断发射端时间发生跳变。

复测时先固定到曾成功的 −30° 场景，保持星历、衰减和接收机启动条件一致。用旧版定时复现首解，再对比新版定时、新版持续，记录首次有效 3D、可用星历卫星数和定位能否保持。通过实板复测前，将这次问题按疑似固件回归跟踪。

2026-11-30 的后续实测使用同一 −30° 场景、旧星历和 55 dB 衰减。新版持续会话 `cab25c4909bff7b6` 的[第一段采样](../artifacts/e316-angles.NU7wrn/receiver.ubx)有 20 个历元，场景卫星均未报告可用星历。北京时间 18:04 的[第二段采样](../artifacts/e316-fix-recovered.P8tbj2/gpspipe.jsonl)仍是同一运行编号，连续 11 个历元出 3D，8 颗卫星参与解算。板端运行环境为 `E200_WEB_NAV=legacy`，实际文件 `brdc0010.22n` 的 SHA-256 与旧镜像一致。两段采样之间没有连续接收记录，因此无法据此测定本轮首解时间或归因。已只读校验 SD 上的旧镜像和回滚入口 `backup-pre-web12-session.ef4noT/uEnv.txt`，未切换镜像或打断会话。
