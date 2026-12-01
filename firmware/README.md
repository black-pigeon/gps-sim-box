# E200 GNSS 板级固件（shell v2）

## E200 固定网络与手动更新 SD（2026-11-27）

当前这块 E200 固定使用 `192.168.3.122/24`（掩码 `255.255.255.0`），默认网关留空。静态配置在 `board/e200/buildroot/interfaces`，台架 Dropbear 同时绑定 `192.168.3.122:22`。部署工具也以该地址为默认值；E316 接收机地址单独管理。

在项目中保留已验证的通用 v4 包和该板的台架 v2 包时，使用以下命令生成带当前网络默认值的台架 v4 包，保持已验收的 v4 PL/PS 配对：

```sh
make -C firmware sd-v4-lab-image
```

生成 `images/e200-gnss-v4-lab-sd.img`（64 MiB 整卡镜像）、对应 `.sha256` 和 `images/e200-gnss-v4-lab-bootfiles.tar.gz`。用户自行将 `.img` 写入整张 SD 卡；如果保留已有 FAT32 启动分区，也可把启动文件包中的六个启动文件放入该分区根目录并替换同名文件。`uEnv.txt` 指向包内 `rootfs.cpio.gz` 和 `e200_gnss.bit`；仅复制网络配置到板端 RAM 不构成持久更新。

台架包从已有板专属包保留 SSH 主机密钥和客户端公钥，使用 `root` 公钥登录。主机可用包目录内的 `known_hosts` 核对：

```sh
ssh -o UserKnownHostsFile=images/e200-gnss-v4-lab/known_hosts \
    -o StrictHostKeyChecking=yes root@192.168.3.122
```

新格式 `e200-gnss-digital-v4-lab-sd-v1` 会在验证时从 rootfs 回读 IP、掩码、SSH 监听地址，并与 manifest 比较。v4 和 DMA 打包在复用旧 rootfs 时也刷新网络文件，避免继承 `192.168.1.10`。这次交付的固件 ID 为 `e200-gnss-digital-v4`，AD9361 设备树仍 disabled；导航 TX 候选另行验收。

本地已完成 SD 镜像 FAT32 全部启动文件读回、rootfs 网络/SSH 配置、v4 PS 哈希及 AD9361 禁用状态核对。证据：`artifacts/e200-network-3-122/verification.json`。用户更新 SD 并恢复连接后，已通过 SSH 确认固定 IP、release、shell 和 FPGA operating，并只读核对卡上六个启动文件与交付包哈希一致，见 `artifacts/e200-network-3-122/boot-3-122.szfbm6mc/`。本轮未代写 SD 或重启板卡。


面向使用 AD9361 的 ANTSDR E200，器件 `xc7z020clg400-2`。在独立启动和板级自检基础上，v2 增加 [GPS1 调试邮箱](../docs/ps-pl-abi.md)。保留 PS DDR/SD/UART0、GEM0 和 AD9361 的 LVDS、EMIO SPI/GPIO、IDELAY 及控制核；应用 IQ 输入、外部 TX 控制和功放使能固定为零。Linux 不自动初始化 AD9361。邮箱用于验证帧传输，不调度样本，也不生成 GPS／北斗信号。

在 `gps_sim` 根目录执行：

```sh
make -C firmware sd JOBS=6
make -C firmware verify-sd
# 可选：同时制作整卡文件（需要 sfdisk、mkfs.fat、mcopy）
make -C firmware sd-image JOBS=6
```

默认使用 Vivado/Vitis 2022.2 及其 ARM Linux 工具链，可通过 `VIVADO_SETTINGS`、`VITIS_SETTINGS`、`ARM_TOOLCHAIN` 指定位置。主机需要 GNU Make、Python 3、Git、Icarus Verilog、`dtc`/`fdtget`、CMake 及 Linux/Buildroot 通用宿主工具。`SOURCE_CACHE=/path/to/checkouts` 可用已有 Git 对象准备本地固定提交；构建只使用本项目源码树。`BUILDROOT_DL` 可指定本地下载缓存。仿真先于 FPGA 实现；Vivado 日志、时序、CDC、DRC 和 XSA 位于 `build/e200-gnss/`。

私有 Vivado 工程和约束放在 `fpga/e200_gnss/`，由 `.gitignore` 排除。可在有私有硬件交付的副本中把同版本 `e200_gnss.xsa` 放到 `build/e200-gnss/`，直接构建软件。打包器只接受包含 `e200_gnss.bit` 和匹配地址表的 XC7Z020 E200 XSA；FPV XSA 不被接受。FSBL、Linux DT 和 SD 侧 bit 均从该 XSA 生成或提取，内核、U-Boot 和 Buildroot 从 [上游锁定提交](sources.lock.json) 独立构建。

`images/e200-gnss-bootfiles.tar.gz` 包含 `BOOT.BIN`、`e200_gnss.bit`、`uEnv.txt`、`zImage`、`devicetree.dtb`、`rootfs.cpio.gz` 和清单。把包内文件放在一张备用 SD 卡的第一个 FAT32 分区根目录，以 SD 启动。使用 `sd-image` 时会生成 `images/e200-gnss-sd.img` 和 SHA-256 文件，并从 FAT32 分区读回核对。保留原 FPV 卡作为回退。`uEnv.txt` 先从 SD 加载 bit，再启动 Linux；任一输入加载失败时不会继续进入 Linux。

通用镜像和台架镜像都会在 `eth0` 启动静态地址 `192.168.3.122/24`，不配置默认网关。通用镜像不带 SSH 服务，用于串口验收。台架镜像提供 SSH/SCP，Dropbear 只监听该地址的 TCP 22，root 登录只接受构建时指定的 Ed25519 客户端公钥，并禁用密码认证和端口转发。请把台架网口接到独立测试网；多块板使用同一默认地址时逐块接入。

在 `gps_sim` 根目录生成一份板专用的主机密钥（同一块板后续构建继续使用它）：

```sh
install -d -m 700 artifacts/e200-ssh
dropbearkey -t ed25519 -f "$PWD/artifacts/e200-ssh/dropbear_ed25519_host_key"
make -C firmware sd-image E200_PROFILE=lab \
    E200_SSH_AUTHORIZED_KEY="$HOME/.ssh/id_ed25519.pub" \
    E200_SSH_HOST_KEY="$PWD/artifacts/e200-ssh/dropbear_ed25519_host_key"
make -C firmware verify-sd E200_PROFILE=lab
```

主机工具需要 `dropbearkey` 和 `ssh-keygen`。台架产物及对应的 `known_hosts` 位于 `images/e200-gnss-lab/`。该目录仅构建用户可访问，镜像内含这块板的 SSH 主机私钥，不应作为通用镜像分发或刷到其他板上。只发布通用镜像时使用默认构建命令。台架镜像启动后，可用独立的主机密钥文件验证 SSH，不用修改本机旧固件的 `known_hosts`：

```sh
ssh-keygen -lf images/e200-gnss-lab/known_hosts
ssh -o UserKnownHostsFile="$PWD/images/e200-gnss-lab/known_hosts" \
    -o StrictHostKeyChecking=yes -o IdentitiesOnly=yes -i "$HOME/.ssh/id_ed25519" \
    root@192.168.3.122 'cat /etc/e200-firmware-release; gnss-board-id && gnss-mailbox-test'
```

需要使用 OpenSSH 的 `scp` 传文件时加 `-O`，沿用同一 `known_hosts` 和客户端密钥选项。

用 PS UART0 `115200 8N1` 查看启动日志，确认 U-Boot 打印 `Firmware e200-gnss-shell-v2` 并成功加载 FPGA 与 Linux。`gnss-board-id` 经 Linux GPIO 字符设备读取 PL 实际返回的 `0x474e0001`。`gnss-mailbox-test` 通过两个专用 UIO 设备提交测试帧，预期最终输出 `GNSS PS/PL mailbox OK`；它不会接触 AD9361。静态 `gnss-ps` 也已放入根文件系统，可用自备历史场景执行[离线 PS 检查](../docs/ps-runtime.md)。

板上验收仍需记录冷启动、标识、以太网和备用卡回退结果。AD9361 SPI 识别、数字接口校准和物理静默需要单独实测；此软件包的文件检查不能代替板上结果。

## v3 单星数字候选

在 `gps_sim` 根目录运行：

```sh
make -C firmware fpga-v3-sim
make -C firmware fpga-v3-cosim
make -C firmware fpga-v3
python3 firmware/scripts/package_sd.py extract-bit build/e200-gnss-v3/e200_gnss.xsa build/e200-gnss-v3/e200_gnss.bit
make ps-arm-static
```

`fpga-v3-cosim` 需要 Verilator，使用真实 PS 生产器和 v3 RTL 验证补帧与 IQ。Vivado 构建把候选 XSA 和报告放在 `build/e200-gnss-v3`，默认 `sd` 仍使用 v2 工程。v3 沿用 v2 的 UIO 地址，使用 `0xA2` ABI；板上须加载 v3 位流才可运行 `gnss-ps run-v3`。参见 [接口定义](../docs/ps-pl-abi.md#e200-v3-单星数字候选abi-0xa2)。

## v4 GPS 多星数字候选

`make -C firmware fpga-v4-cosim` 运行多星联仿，`make -C firmware fpga-v4` 使用本地私有 RTL 在 `build/e200-gnss-v4` 单独生成 XSA 与报告。默认 SD 构建仍使用 v2；v4 的 AD9361 发射端保持禁用。PS 端使用 `make ps-arm-static` 交叉编译，`run-v4` 在操作 UIO 邮箱前检查 ABI `0xA3`。详见 [PS/PL ABI](../docs/ps-pl-abi.md#e200-v4-gps-多星数字候选abi-0xa3)。


### E200 台架 SD 卡 v4 更新（2026-11-26）

`192.168.3.122` 这块台架板使用 `e200-gnss-digital-v4`。SD 卡仍使用 v2 的 `BOOT.BIN`、内核与设备树；`uEnv.txt` 选择独立的 `e200_gnss_v4.bit` 和 `rootfs-v4.cpio.gz`，后者内置匹配的 `gnss-ps`。AD9361 保持禁用。通用 `make -C firmware sd` 的默认产物仍是 v2。

用 `cat /etc/e200-firmware-release` 和 `gnss-board-id` 检查台架版本与板壳标识，有历史场景文件时用 `gnss-ps run-v4 RINEX 1005 8` 验证 v4 邮箱和数字播放。`gnss-mailbox-test` 是 v2 专用诊断。实板结果见 [PL 上板记录](../docs/e200-pl-bringup.md#v4-实板更新与数字验收2026-11-26)。

回退时，在 SD 第一分区对 `backup-pre-gnss-v4/` 内的 `SHA256SUMS` 执行校验，再将该目录内的 `manifest.json`、`SHA256SUMS` 和 `uEnv.txt` 恢复到分区根目录（最后恢复 `uEnv.txt`）。原有 v2 文件仍在分区根目录；用恢复后的清单校验分区根目录，再同步、卸载并重启。若网口不可用，可在另一台主机挂载 SD 卡恢复同样三个文件。

### v4 数字版通用 SD 包

`make -C firmware sd-v4-image` 从已校验的通用 v2 包、实测 v4 XSA、配对的原版 ARM `gnss-ps` 及其构建清单生成 `images/e200-gnss-v4-sd.img`、镜像校验和、引导文件包及版本清单。`sd-v4` 只生成文件包；默认 `sd` 仍为 v2。输入可通过 `V4_BASE`、`V4_XSA`、`V4_PS`、`V4_BUILD_CHECKSUMS` 指定。打包校验 v2 启动文件、v4 位流与 XSA、PS/PL 的锁定散列和 FAT32 文件读回；通用包不含台架 SSH 密钥。包内 PS 保持已上板版本；新增诊断程序按 [PS 运行说明](../docs/ps-runtime.md) 独立构建并可从 RAM 执行。这里的可重复是指从相同校验输入重建相同引导文件内容，整卡 FAT 元数据可能变化。

板上 v2 回退目录 `backup-pre-gnss-v4/` 是台架专属备份，保留配套的 `uEnv.txt`、位流和根文件系统。板上更新采用独立的 v4 位流和根文件系统文件名，v2 的两份原文件仍留在原位。回退前先核对 v2 备份及原位文件，恢复 v2 的 `manifest.json`、`SHA256SUMS`，最后提交 `uEnv.txt`；读回校验后重启，核对 v2 release、邮箱自检、AD9361 禁用及 SSH。`bash tools/e200/rehearse-v4-sd-rollback.sh` 复用台架输入，在一次性的本地 FAT32 镜像副本上验证两次切换和回退后的文件内容。台架 SD 卡本轮未回退重启。


E200 定长数字 IQ 的独立 DMA 候选见 [v4 DMA 采集操作](../docs/e200-iq-dma.md)。运行 `make -C firmware sd-v4-dma-image` 生成单独镜像；板端临时验收使用 FPGA Manager 和设备树覆盖，可在原启动会话中恢复原 v4。

E200 固定向量 TX 台架档见 [AD9361 接口交接](../docs/e200-ad9361-handoff.md#第二阶段独立-tx-台架档)。`make -C firmware fpga-tx-bench` 构建私有位流和 ILA 探针；`make -C firmware tx-bench-spi` 为已构建的台架内核离线生成 SPI 传输模块和独立叠加文件。这两个目标均不打包或更新 SD。数字回环和实际射频传导分别验收。
