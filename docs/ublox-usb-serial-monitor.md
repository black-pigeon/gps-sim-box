# Linux 主机直连 u-blox 串口观测

接收路径：u-blox → USB 转串口 → Linux 主机。直接在主机看原始 NMEA，或用本地桌面窗口查看定位和卫星。无需 E316、SSH 或项目网页。

## 首选：启动项目的串口监视器

```bash
python3 tools/ublox/gps-serial.py
```

在下拉框中选串口，点「连接」。程序自动使用 9600、8N1、无流控，只接收数据，不发送配置命令。也可以把设备路径作为参数传入，窗口打开后会自动连接：

```bash
python3 tools/ublox/gps-serial.py /dev/ttyUSB3
```

窗口显示经纬度、可用的高度信息、定位状态与卫星 C/N₀。「NMEA 报文」页保留最近 40 条通过校验的句子。定位数据超过 5 秒未更新后清空。若显示「收到字节，但没有有效 NMEA」，可检查模块是否只输出二进制 UBX；本程序解析 NMEA。程序使用 Python 3 和系统 Tk（Ubuntu/Debian 上缺少时安装 `python3-tk`），无需 gpsd 或其他 Python 软件包。权限不足时只需处理下面的串口权限，无需手动设置波特率。

## 1. 找到串口并检查权限

```bash
ls -l /dev/serial/by-id/ /dev/serial/by-path/
port=/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
readlink -f "$port"
ls -lL "$port"
id -nG
```

当前这台主机上，新接入的 CH340 列为 `usb-1a86_USB_Serial-if00-port0`，当前映射到 `/dev/ttyUSB3`。重新插拔后设备号可能变化。如果同时连接多个没有唯一序列号的同型号转换器，按 `/dev/serial/by-path/` 的物理 USB 端口选择。

如果设备属于 `root:dialout` 且提示 `Permission denied`，在主机自己的终端给当前用户临时授权（重新插拔后通常需要重做）：

```bash
sudo setfacl -m "u:$(id -un):rw" "$(readlink -f "$port")"
```

经常使用该设备的话，也可以执行 `sudo usermod -aG dialout "$(id -un)"`，然后注销并重新登录，让新会话获得 `dialout` 组权限。不要以 root 身份启动监视器。

## 2. 用 picocom 看原始 NMEA 并保存一轮日志

先关闭 CuteCom、旧的 picocom 会话和任何已占用该设备的 gpsd 实例。同一时间只让一个程序打开串口。Ubuntu/Debian 上缺少 `picocom` 时可安装同名软件包。

```bash
port=/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
mkdir -p "$HOME/gps-logs"
log="$HOME/gps-logs/ublox-$(date +%Y%m%d-%H%M%S).nmea"
picocom --baud 9600 --databits 8 --parity n --stopbits 1 --flow n \
  --logfile "$log" "$port"
```

`8N1` 是 8 数据位、无校验、1 停止位。不用在窗口键入任何内容；除退出快捷键外，键入内容可能被转发到接收机。退出时先按 `Ctrl+A`，松开后再按 `Ctrl+X`。日志保存在 `~/gps-logs/`，内容是接收字节，不包含主机逐行时间戳。

即使没有定位，只要串口配置了周期性 NMEA 输出，仍应持续看到 `$GNGGA`、`$GNRMC` 等报文。完全没字节时先检查设备号、权限及占用（`fuser -v "$port"`），再确认模块输出设置、供电、模块 TX 到转换器 RX 和共地。若有字节但不是可读的 `$...` 文本，检查是否仍是 9600/8N1，及模块是否只输出二进制 UBX。一次开机信息后没有连续报文，属于串口侧尚未确认，不能据此判断发射质量。

## 3. 可选：用 xgps 看独立桌面窗口

Ubuntu 22.04 可安装 `gpsd` 和 `gpsd-clients`。先退出 picocom。第一个终端运行本地解码服务，固定 9600/8N1，并禁止服务向接收机写配置：

```bash
port=/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0
gpsd -N -n -b -s 9600 -f 8N1 -S 2948 "$port"
```

保持该终端打开。在第二个终端运行：

```bash
xgps 127.0.0.1:2948
```

窗口显示定位状态、经纬度和卫星表。终端版可用 `cgps 127.0.0.1:2948`（Ubuntu 22.04 由 `gpsd-tools` 提供）。如果系统已启动另一个 gpsd 并打开同一串口，应先解决占用，不要在两个服务上同时采集。不要把台架接收机接入主机的授时配置。

## 4. 怎么用报文做接收端验收

| 数据 | 看什么 |
| --- | --- |
| `GSV` | 记录同一批 GPS 卫星的每星 C/N₀（dB-Hz），以及有读数的星数。跟踪到信号不代表已解出定位。 |
| `GSA` | 定位类型 `1`/`2`/`3` 分别是无解、2D、3D；同时看实际参与解算的卫星。 |
| `GGA` / `RMC` | `GGA` 定位质量 `0` 或 `RMC` 状态 `V` 表示对应报告无有效解。出解后将经纬度与台架已知坐标比较。 |

在屏蔽台架上，先保留一段背景报文作为对照。每轮分别记录主机看到的测试开始时刻和首个有效 3D 的时刻，再记录 3D 定位能否连续保持、参与解算星数和位置误差。对照轮次保持同一接收机、接线、测试场景和接收机初始状态。不要用 NMEA 中接收机报告的 UTC 与主机时钟相减来算首解时间。监视数据反映的是这套接收链路的表现，C/N₀ 不能代替发射端的绝对功率测量。
