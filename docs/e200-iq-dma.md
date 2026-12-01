# E200 v4 DMA 数字 IQ 采集

`v4-dma` 是独立的 E200 数字诊断版本。它从 v4 八通道求和输出旁路取样，经 FCLK0 同域的 4,096 样本 FIFO、32 位 AXI Stream、单路 AXI DMA S2MM、64 位 HP0 写入 DDR。现有 GP0 邮箱、PS v4 ABI `0xA3`、采样率以及 AD9361 禁用状态保持不变。数据先到 DDR，采集完成后再通过以太网取回。

首版最多采 1,536,000 对（7.68 MS/s、200 ms、6,144,000 字节），使用 Linux DMAengine 和 6,144,000 字节一致性缓冲；不做连续网络流。没有 AXI 背压返回给 GNSS 生成器。FIFO 满或 64 位样本标签不连续时捕获失败，内核不向用户态交付部分结果。成功需收到 DMA 完成及 PL 的精确计数和 `TLAST` 完成状态。射频链路和接收机定位结果不属于这个抓点的验收。

```sh
make -C firmware fpga-v4-dma-sim iq-dma-diagnostics
make -C firmware fpga-v4-dma
make -C firmware sd-v4-dma-image
```

`iq-dma-tools` 使用现有 `firmware/build/e200-gnss/linux` 的内核配置及导出符号；如果还没构建，先运行 `make -C firmware linux`。候选 SD 镜像生成到 `images/e200-gnss-v4-dma-sd.img`，来自已校验的 generic v4 基础包，增加候选位流、设备树、内核模块、ARM 采集工具和独立的 `gnss-ps-iq-diag`。使用另一张测试卡可单独启动它。默认实验脚本走 RAM，不把候选写入当前 SD。

### 台架验证

运行 `bash tools/e200/run-iq-dma.sh`。默认目标为 `root@192.168.1.10`；需要已有的实验室 SSH 主机密钥及身份文件；使用 `iq-dma-diagnostics` 构建的 ARM 诊断程序和主机回放程序。可用 `E200_IQ_BOARD`、`E200_IQ_KNOWN_HOSTS`、`E200_IQ_IDENTITY`、`E200_IQ_PS` 覆盖。场景为 `scenarios/gps-v4-static.conf` 的固定历史八星场景，预期从零号样本开始。

脚本先读回并校验当前 SD 的 v4 位流，再在 tmpfs 中暂载候选和设备树覆盖。依次采满长度 ramp、触发无输入超时、测试超时后的短 ramp、运行八星场景抓前 200 ms；最后卸载驱动、撤掉覆盖、还原原 v4 位流，并核对开机 ID、邮箱和 AD9361 状态。不写 SD 启动文件。工作目录为 `artifacts/e200-ps-pl/v4-dma/run.*`，存放板端日志、IQ、SHA-256 和主机比较结果。

ARM 诊断程序的 `run-scene-v4-trace RINEX CONFIG frames.gps1` 只记录板上邮箱确认提交成功的 GPS1 帧。主机用 `gnss-iq-reference` 将这些帧独立回放为 `reference.sc16le`，再对照捕获逐样本验证。两种 CPU 独立计算轨道和量化时，有些样本落在不同的载波查表格点；以实际提交帧为参考才能做精确的 PL 验收。

也可在已加载诊断版的板上直接运行 `gnss-iq-capture ramp > ramp.iqcap`，`gps` 模式需先从 stderr 确认 `IQ ARMED`，再从另一个进程启动数字场景。二进制文件以 32 字节小端头起始（`E2IQ`、版本、模式、采样率、首个 `u64` 标签、样本数、状态），后接 I/Q 各 `int16` 的交织 SC16LE。主机示例：

```sh
python3 tools/e200/check-iq-dma.py ramp.iqcap --expect-samples 1536000
python3 tools/e200/check-iq-dma.py gps.iqcap --expect-samples 1536000 \
  --expect-first 0 --reference reference.sc16le --extract gps.sc16le
```

MATLAB R2020b 可直接加载主机校验后的裸数据：

```matlab
fid = fopen('gps.sc16le', 'rb', 'ieee-le');
sc16 = fread(fid, [2, Inf], 'int16=>double');
fclose(fid);
iq = complex(sc16(1,:), sc16(2,:));
```

控制 GPIO `0x43c40000` 的通道 1 写命令（bit 31 START、30 CLEAR、29 RAMP、`[22:0]` 样本数），通道 2 读状态（bit 31 DONE、30 OVERFLOW、29 GAP、28 BAD_LENGTH、27 BUSY、`[22:0]`已进 FIFO 数）。`0x43c50000` 的两通道读本次冻结的标签低/高字。DMA 寄存器 `0x40430000`，`IRQ_F2P[0]`，诊断候选不改变原有邮箱地址。


### 2026-11-26 实板验收

`artifacts/e200-ps-pl/v4-dma/run.VR8heN/` 保存了本轮证据。200 ms ramp、超时后的 65,538 对恢复测试、200 ms 八星 GPS 全部逐字一致。GPS 样本区间 `[0, 1536000)`，跨 100 ms 参数窗口；板端提交共 11 帧，生成 7,718,400 个样本，零削顶、自然排空前队列最低 2 帧。DMA 无输入超时用例会看到 Xilinx 驱动的停止告警，随后硬件复位后的短 ramp 和八星会话均成功。

MATLAB R2020b 读取 `gps.sc16le` 和 `reference.sc16le` 并逐值相等。Vivado 100 MHz FCLK0 布线后 WNS +0.116 ns、WHS +0.036 ns。原 v4 同次启动恢复，SD 启动文件经只读挂载复核 SHA-256 全部通过，AD9361 仍禁用。独立候选镜像做了 FAT32 文件读回；未将该镜像写入或用于启动台架。
