# 在主机上查看 E316 的 GPS 数据

E316 的 `gpsd` 读取板载 u-blox（`/dev/ttyPS1`），主机通过 SSH 获取 `gpspipe -w` 的 TPV 定位报文和 SKY 卫星报文。本工具只在主机运行，浏览器、Python 和 SSH 之外无需安装依赖；E316 需已有 `gpsd` 和 `gpspipe`。

在主机终端的项目根目录执行（E316 地址改变时替换地址，SSH 按平常的方式登录）：

```bash
ssh -T root@192.168.2.1 'exec gpspipe -w --nobuffer' | \
  python3 tools/e316/gps-monitor.py
```

打开 `http://127.0.0.1:8090/`。按 Ctrl+C 结束。若端口被占用，在 Python 命令末尾加 `--port 8091` 并打开对应地址。若 E316 上只有直接读取串口的 `gpsmon /dev/ttyPS1`，先退出该程序并让已有 `gpsd` 服务接管串口；不要让两个程序同时读取。主机无需访问 E316 的 2947 端口，也无需对外开放它。

- 定位状态和坐标来自 TPV。只有报告 `mode=2/3` 且坐标有效时显示定位；椭球高与海拔分别显示。误差是 `gpsd` 转发的估计值，不是与台架目标点相减得到的实测偏差。
- 天空图和 C/N₀ 表来自 SKY；缺少方位或仰角的卫星不会画在天空图上。同一时间戳的 DOP 更新保留该历元已有的卫星明细。SKY 没有上报卫星计数或列表时显示「—」或提示未提供明细；只有报告计数为零或给出空列表时才会显示零。选中的设备若非 `/dev/ttyPS1`，可用 `--device` 指定。
- 接收机 UTC 与主机最新收包 UTC 分开显示。默认 5 秒没收到对应报文就清掉当前的定位或卫星状态；如果整个输入流结束，显示“数据流已断开”。

记录数据时，可在管道中增加 `tee`：

```bash
ssh -T root@192.168.2.1 'exec gpspipe -w --nobuffer' | \
  tee e316-capture.jsonl | python3 tools/e316/gps-monitor.py
```

离线检查采集文件：

```bash
python3 tools/e316/gps-monitor.py --replay e316-capture.jsonl
```

回放按报文顺序逐条显示，节奏不代表原始报文间隔。结束后保留最后一份定位和卫星报文，始终标明是历史记录。
