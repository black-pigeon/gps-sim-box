# E200 GNSS 固件目录

最终固件构建、Linux/U-Boot/Buildroot 配置、设备树、驱动、应用打包和 SD 镜像都放在此目录及项目自己的 `build/`、`artifacts/`、`images/` 下。目录形式参考 `fpv_capture/firmware`，不引用其绝对路径或已构建 XSA。

当前已有固定上游版本锁和 E200 U-Boot 板级基础文件，来自已记录哈希的参考。完整构建 Makefile、GNSS 设备树、PL 控制驱动、Buildroot GNSS 包和匹配 XSA 尚未生成，当前不能制作可用固件。

集成顺序：GNSS RTL/接口定版→独立 XSA 验证→设备树/驱动→根文件系统应用→启动文件一致性校验→默认静音的 SD 包→实板验证。已有控制库可先通过根目录 `make arm` 独立交叉编译。
