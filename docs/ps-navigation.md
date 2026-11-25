# PS GPS 导航软件库

`app/gnss/` 是纯 C 软件模块，可在主机运行、为 E200 PS/Linux 交叉编译。公开接口在 `app/gnss/include/gnss_navigation.h`，CMake 目标为 `gnss-navigation`，链接时需要 libm。没有网络、SDR、MMIO 或 PL 调度副作用。

## 当前接口

| API | 输入与结果 |
| --- | --- |
| `gnss_sem_read` | 本地 SEM 文件、显式周数/年龄/健康策略 → 32 槽历书集合 |
| `gnss_nav_build_pages` | 历书集合、电离层/UTC/闰秒、有效区间 → SF4/5 语义页面库及可选量化回读 |
| `gnss_nav_get_page` | 页面库、子帧/页号、实际页面前沿 GPST → word3–10 的八个24位源字 |
| `gnss_eph_quantize` | 广播星历校验与21个连续字段的量化回读 |
| `gnss_nav_complete_simulation_pages` | 保持已有35页，显式补足15个模拟页面 |
| `gnss_lnav_encode_word` / `gnss_lnav_decode_word` | 24位源字与前字状态 → 30位字、校验及下字状态 |
| `gnss_lnav_build_stream` | 同源星历、完整页面库、显式页相位和标志 → 有界SF1–5字流 |
| `gnss_lnav_lookup` | 已校正的卫星信号时间 → 导航位、符号、码周期和码相位 |

返回 `GNSS_OK` 表示成功；其余为参数、I/O、格式、范围、过期、周歧义或缺页错误。可选 `gnss_error` 提供错误码、读取行号与消息；行号0表示不适用。任何失败均保留所有数据输出。输入与相同类型的量化回读可以使用同一对象，不同类型对象不得重叠。调用者各自持有文件和缓冲区，模块没有全局可写状态。

时间采用完整 GPST 周和已归一化周内秒（`week=0..1000000`、`0<=tow<604800`）。有效期为非空 `[start_time,end_time)`；页面查询检查整个 `[start,start+6)`，页尾恰等于区间终点允许。`start` 必须是该页实际前沿，不能用包含它的 SF1 帧起点代替。历书参考周、UTC参考周及闰秒参考周与有效期两个端点周差均不得超过127，避免8位广播周歧义；接口不替调用方推断物理有效期。

## SEM 支持子集

格式依据：[CelesTrak SEM 格式说明](https://celestrak.org/GPS/almanac/SEM/definition.php)，该说明引用 ICD-GPS-240D。以下是本工程支持范围，不宣称覆盖全部合法 SEM 文件：

- 记录数1..32，标题1..24个字符，PRN唯一且为1..32；实际记录数必须精确匹配。格式允许的零记录文件在本接口中拒绝。
- SVN为0..255，也可留空（保留为0）；URA索引0..15；健康码0..63；配置四位拆为低三位配置0..5及最高位A-S，保留配置6/7拒绝。
- 支持LF和CRLF、十进制E/e/D/d指数；非有限值、非法字符、内嵌CR、超长行、额外token/记录及截断失败。无需联网获取输入。
- SEM角度与角速度为半圆单位，公共接口统一转换为弧度及弧度/秒；`delta_i` 为相对0.30π的偏移。连续字段采用最近舍入、半LSB远离零，返回回读值供后续轨道/电文同源使用。SEM读取结果保留原始数值，构页时量化。
- `week_modulus` 必须显式选择0（文件使用完整周）、256或1024；不从数值猜测。模周按场景完整周恢复最近世代，半周期距离拒绝。完整周模式是本工程支持的输入扩展。
- `max_age_s` 为调用方的年龄策略，要求大于0且不超过28天；检查恢复后参考时刻与场景时刻的真实绝对差，不按周内秒取模。该上限不代表轨道精度保证。
- 必须显式选 `GNSS_SEM_ALL_DATA_BAD`。SEM六位健康的高位只能表示数据健康摘要，无法恢复具体八位故障原因；高位1映射为八位健康的高三位111，低五位保持。健康63记录仍保留，构页时该星发送dummy历书及健康63。

`gnss_almanac_set.sv[PRN-1]` 由 `present` 标明存在，`count` 与存在数一致；集合共用完整周/toa，toa为0..602112内4096秒整数倍。直接构造集合时同样校验健康8/6位一致、配置、物理范围和广播量化宽度。缺失槽忽略内容，构页健康取63、配置取0。

## 构页与复用边界

生产后端调用固定、未修改的 multi-sdr-gps-sim `navmsg.c:eph2sbf`，在调用前校验并量化，适配层显式修正健康/配置/A-S。来源提交、许可证、隔离curl头依赖的方法见 `multi-sdr-reuse.md`。

每个页面库提供35页：32个历书/dummy槽、SF4页18，以及SF4/SF5的两个页25。`page[sf-4][number-1]` 中其他SF4槽 `present=0`；查询返回 `GNSS_E_MISSING`。payload包含Data ID/SV ID，不含TLM/HOW、校验或数据反相，word10最后两位在源数据中为0。读取时重查页结构、dummy模式和有效期，不重新解码验证任意手动编辑的正文语义。

UTC/电离层/未来闰秒均须显式输入，不从SEM推断、也不使用上游内置默认。系数单位与既有MATLAB语义编码器相同（电离层系数保留半圆模型单位）。C完整LNAV、RINEX、轨道传播和固定多星参数场景现已接合，见 `ps-scene.md`；连续IQ和板端应用仍未实现。

## 完整电文和模拟页面

`gnss_nav_complete_simulation_pages` 是调用者显式选择的测试策略：未提供的保留页面有效载荷置0；SF4页13使用NMCT不可用AI=10；页17特殊消息最多22个ICD允许字符，余位补空格。它保留已有页面，不伪造缺失的历书/UTC/健康页，也不声称保留页面等于真实广播内容。重复调用不会替换已存在的消息页。

`gnss_lnav_build_stream` 由调用者持有字缓冲；起点必须是归一化的30秒边界，首个页号1..25，长度1..240帧，每帧50个30位字。数组顺序为帧→SF1..5→word1..10。输入必须提供完整50页，随后对实际使用页面检查整个6秒有效区间，对整个流检查星历年龄；容量不足、缺页或过期不提交任何部分输出。选项显式包含fit、AODO、alert、anti-spoof和integrity。

`gnss_lnav_lookup` 输入 `gnss_range_result.signal_time`，不可再次加卫星钟差。使用完整GPST检查排他终点，随后处理毫秒边界舍入；同周/跨周终点前一ULP仍有效。输出码周期相对流起点，不是全局GPS周码周期。

以下函数演示已归档测试文件的接合；`io` 必须由调用方显式提供，不能把示例的历史周当成当前有效场景：

```c
#include "gnss_navigation.h"

int build_archived_test(const gnss_iono_utc *io, gnss_page_bank *pages,
                        gnss_almanac_set *back, gnss_error *error)
{
    gnss_sem_options options = {
        .scenario = {2446, 61440}, .week_modulus = 1024,
        .max_age_s = 302400, .health_policy = GNSS_SEM_ALL_DATA_BAD
    };
    gnss_almanac_set input;
    int rc = gnss_sem_read(
        "reference/multi-sdr-gps-sim-core/sample_almanac.al3",
        &options, &input, error);
    if (rc) return rc;
    gnss_interval validity = {{2446, 61380}, {2446, 61500}};
    return gnss_nav_build_pages(&input, io, &validity, pages,
                                 back, NULL, error);
}
```

归档文件原始周为398，按上述显式模式恢复为2446，toa为61440；此选择仅为离线回归。版本及原字节SHA256由 `reference/source-manifest.json` 固定，构建不依赖用户可变参考checkout。

## 验证

`make test` 的 `gnss-navigation` 组运行SEM、错误输出原子性、周世代/年龄、全部64种健康映射、保留配置、缺页/六秒有效期、字面布局及正负边界测试。`make arm` 产生 `build/arm/app/gnss/libgnss-navigation.a`；交叉编译不等于ARM执行或板端耗时验收。

`make reference` 输出生产库结果 `build/reference/ps-navigation.json`，携带生产文件/SEM fixture哈希和固定上游提交。`make matlab` 用独立MATLAB语义编码器核对三组数据（完整合成、稀疏合成、归档SEM），逐字相同的105页、65条量化回读记入导航报告 `ps_navigation`。原multi-SDR向量与生产后端共享核心，不作为彼此独立的正确性证明；另外保留字面预期和独立MATLAB比较。归档SEM证明格式/布局接合，不代表实时数据或可定位波形。
