# GPS PS 数值与参数帧实施计划

> 延续用户已批准的T04/T05架构与本轮继续实施授权。在当前分支顺序执行，不操作硬件、不公开FPGA源码。

**目标：** 建立GPS基带参数的整数表达、可移植序列化和有界主机消费模型，验证连续相位与故障拒收。采用已有64位载波、周期内Q32.32码相位、独立码周期设计。

**边界：** 本次定义软件协议版本1，不分配MMIO地址，不冻结插值/滤波/最终RF参考面；样本号属于声明的基带采样率。真实场景100ms线性近似精度、板端预取/耗时仍需后续验收。本次不实现IQ或声称完整T04/T05完成。

## 1. 数值转换与累加模型

文件：`app/gnss/include/gnss_numeric.h`、`numeric.c`、`tests/test_numeric.c`。

- [x] 测试先验证缺失接口；输入为采样率、码/载波相位、码/载波Hz及Hz/s、幅度、码周期。
- [x] 载波相位uint64 modulo2^64；有符号步进/每样本步进变化int64 Q0.64。码相位帧内Q32.32、运行时另保留32位小数；码步进u64、变化i64，均为64位小数。离散递推先输出相位，再相位加旧步进，再更新步进。
- [x] GPS基带采样率4..100MHz；码Hz1020000..1026000，载波±20kHz；载波变化率±1000Hz/s、码变化率±1Hz/s；幅度unsigned Q1.15为0..32767。拒绝NaN/Inf、超范围、码周期溢出和错误相位。转换先临时计算再提交。
- [x] 模型逐样本更新；UPDATE只替换步进/变化率/幅度；不重置相位。额外无变化率快速推进验证48小时周期计数和64位回绕。
- [x] C 检查舍入和边界；Python 整数独立模型核对 48 小时累加和正负变化率；记录仅整数转换误差的预算，区别于场景近似误差。

## 2. 软件线协议

文件：`app/gnss/include/gnss_wire.h`、`wire.c`、`tests/test_wire.c`。

- [x] 检查 CRC-32/ISO-HDLC 的 `123456789=CBF43926`；由 Python `struct`/`zlib` 生成并固定完整字节向量，与 C 逐字节对照。
- [x] 帧头40字节：magic GPS1/u32、version/u16、kind/u16、length/u32、sample_rate/u32、generation/u32、channels/u16、events/u16、apply_sample/u64、end_sample/u64。
- [x] 每通道80字节：slot/u8、svid/u8、amplitude/u16、reserved/u32、code_epoch/u64、code_phase/u64、carrier_phase/u64、code_step/u64、carrier_step/i64、code_delta/i64、carrier_delta/i64、reserved/16字节。
- [x] 每事件16字节：sample/u64、slot/u8、sign/i8、reserved6；末尾CRC32小端。最多8通道、512事件；INIT=1/UPDATE=2。
- [x] 拒绝坏版本/长度/CRC/保留位、重复slot/SVID、缺失首事件、乱序或越界事件、样本率及数值无效；UPDATE相位字段必须为0。

## 3. 主机队列模型

文件：`app/gnss/include/gnss_queue.h`、`queue.c`、`tests/test_queue.c`。

- [x] 深度8完整帧事务入队；首帧INIT，后续UPDATE须保持generation、采样率、通道映射且紧密衔接。
- [x] 按绝对样本推进；INIT装载、UPDATE只改步进/幅度；事件按每星样本生效。缺帧进入锁存FAULT/静音，错误输入拒收且不损坏队列。
- [x] 测试满队列、迟到、代次、映射、缺符号、CRC、连续相位、终点欠载以及reset恢复。

## 4. 验证与交付

- [x] 主机CTest、ARM编译、ASan/UBSan、现有MATLAB回归和独立Python字节/整数对照。
- [x] 更新 `ps-numeric-budget.md`、`ps-pl-abi.md` 和进度。
- [x] 来源哈希与可提交文件范围审计；不推送远端。
