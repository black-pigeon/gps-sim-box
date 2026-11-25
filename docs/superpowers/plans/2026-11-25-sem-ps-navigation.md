# SEM历书与PS C电文模块实施计划

> 延续用户已批准的SEM读取/C电文核心复用路线；测试驱动执行，独立审查后本地提交。

**目标：** 在主机及E200 ARM交叉构建纯软件`gnss-navigation`库，严格读取SEM并复用已固定multi-sdr-gps-sim C核心产生SF4/5语义页，与MATLAB独立逐页对照。

**依据：** `docs/multi-sdr-reuse.md`、`docs/gps-reference-contract.md`、CelesTrak SEM格式说明（引用ICD-GPS-240D）及IS-GPS-200N。沿用gps_sim独立分支，FPGA继续本地忽略，不操作硬件/RF。

## 输入输出契约

- 公共头`app/gnss/include/gnss_navigation.h`定义GPST、适用区间、32槽历书集合、UTC/电离层、页面库和错误码。公共角度为弧度，内部SEM/上游按半圆转换。
- `gnss_sem_read(path,options,out,error)`只读取本地文件，失败保留原out。options显式提供场景GPST、周数模式0(完整)/256/1024、最大年龄(>0且≤28天)、汇总健康转换策略`GNSS_SEM_ALL_DATA_BAD`。模周采用最近完整周并拒绝半周期歧义；同时核对真实绝对年龄。
- SEM记录数1..32，严格匹配数量；PRN唯一1..32，SVN0..255可空，URA0..15；数值有限、支持E/e/D/d，拒绝附加token/截断/非法语法。配置低3位0..5，最高位保留为A-S；健康63保留诊断记录但不生成该星历书页。6位健康高位为1时采用明确的保守8位映射：高3位置111(所有数据坏)，低5位原样，不能声称原始文件给出了具体故障原因。
- `gnss_nav_build_pages(almanac,iono_utc,validity,pages,back_almanac,back_utc,error)`先校验全部值/量化范围/共同周toa，再调用未修改C核心。修正健康63/配置/A-S策略，生成32个历书或dummy槽、页18和两个页25，其余SF4页`present=0`。返回量化回读值供后续传播同源使用。失败不修改任何输出。
- `gnss_nav_get_page(pages,sf,number,start,out,error)`验证结构和页面发送的整个6秒覆盖适用区间；不提供完整C帧调度器。原上游`generateNavMsg`不作为公开入口。
- `tests/reference/export_ps_navigation.c`调用生产库，输出语义页、SEM导入元数据和量化回读JSON，MATLAB使用既有编码器独立核对。保留原离线参考，不让上游实现与自己的输出互相证明。
- 固定上游`almanac.c`和SEM测试文件来源/哈希；从record reader改造严格解析，下载/GUI/全局状态剥离。生产后端用带MIT声明的精简almanac类型隔离上游curl头依赖，固定原文件不改，不引入伪curl头或ARM网络依赖。

## 执行清单

- [x] 先写SEM及C页构建测试：文件存在、单位、配置/健康、周世代/年龄、精确计数、拒绝路径和输出原子性；观察未实现失败。
- [x] 实现公共契约、严格SEM读取、纯软件后端和CMake主机/ARM目标。测试覆盖字面布局和量化正负边界。
- [x] 导出生产C向量，MATLAB核对归档SEM和合成值、所有有效页面/量化回读及有效期；保留来源提交与fixture哈希。
- [x] 完整`make test`、`make arm`、`make matlab`，补独立审查/源码范围检查，更新能力边界和本地提交。未完成项：其他SF4页策略、PS帧/位流、RINEX C接合、IQ事件和多星场景。
