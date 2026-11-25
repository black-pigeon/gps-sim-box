# GPS 浮点参考与电文开发约定

状态：T02 部分实现。已有广播量化、LNAV 字编码/校验、SF1–3、显式 SF4/5 页面校验、整帧/位流编排及信号时间查询。已增加历书/电离层/UTC/健康配置正文编码；已有PS C严格SEM导入和语义页库；尚缺其他SF4页策略、完整C帧/位流与场景引擎。基于已归档 IS-GPS-200N 和两份修订，完整文档版本/哈希见 `reference/specifications.json`。

## 数据与时间

`scenarios/gps_static_reference.json` 固定 GPST 周 2190、周内秒 518400，即历史 GPS 历元 2022-01-01 00:00:00 GPST；不是 UTC，不额外添加闰秒。使用项目内归档 GPS 星历。位置 `[6378137,0,0] m` 是 WGS84 赤道/本初子午线上的人工测试点，非用户所在地。

健康星历按每个 PRN、完整周数和真实年龄选择；为发射时刻和整个短场景预留有效区间，禁止只对周内秒取模后重复使用过期数据。静态场景先按仰角排序选最多 8 星，结果保存为测试证据；不是承诺所有历元都有 8 颗可用星。该 JSON 当前只表达输入，不宣称存在公开的场景加载 API。

轨道和电文必须使用同一份按广播精度量化后回读的星历。`[q,back,meta]=gnss.gps_quantize(e)` 分别返回广播整数、回读星历和逐字段位宽/单位缩放/舍入误差。`q` 的整数以 double 精确表示，负值仍为有符号逻辑值；仅在电文字段拼接时转补码。`back` 可交给 `sat_state`/`range_model`，原始输入不修改。未来场景必须显式传递 `back`，现有接口不会自动替换调用方的星历。

量化按 IS-GPS-200N 表 20-I/20-III，采用最近舍入、恰好半 LSB 时远离零；这是本项目明确的实现规则。弧度输入在角度/角速度字段使用含 π 的 LSB 转换。字段越界、非有限值、复数、非法离散值及不支持的物理范围报错。输入的 `toe/toc` 及完整周数必须一致，IODE 必须等于 IODC 的低 8 位；表 20-XII 的保留 IODC 和 L2 code 的 `00/11` 被拒绝。

URA 从正数米值映射到覆盖该值的最小上界档；`-1` 或大于 6144 m 对应 index 15。`back.ura` 保留输入的米值，广播索引以 `q.ura_index`/`meta.ura_index` 为准。`fit_hours` 不用于推断广播 fit/AODO，不把 RINEX 的缺省 0 当成可靠状态。

接收时刻→几何发射时刻→卫星信号时间→码周期/导航位，全部来自同一链路。现有 `range_model` 分别输出 `transmit_time` 和 `signal_time`；新增调度不得再次重复卫星钟差或地球自转修正。真空传播暂不加入电离层/对流层，比较时对照模型保持相同假设。

## 当前电文 API

| API | 输入/输出和边界 |
| --- | --- |
| `gps_lnav_word(data,previous,terminate)` | 24 位源数据、两位前字状态 → 30 位 uint32 字、下一状态、实际源数据；`terminate=1` 求解 d23/d24，使末尾 D29/D30 归零 |
| `gps_lnav_decode(word,previous)` | 检查校验并去除数据反相，返回源数据和下一状态；需已知同步和前字状态，不搜索帧头 |
| `gps_lnav_ephemeris(e,t,options,previous)` | 返回 `words,next,data,back`；`words/data` 为 3×10 uint32，依次是 SF1、SF2、SF3 的 10 个字；只覆盖 18 秒 |
| `gps_lnav_page(sf,page,payload)` | 验证 SF4/5 页号、Data ID、对应 SV ID、8 个24位源字和末尾非信息位；返回结构体；不验证历书/UTC等正文语义 |
| `gps_lnav_dummy(sf,page)` | 仅为分配给历书的页面生成 SV ID 0、182位交替数据的 dummy 页面，不能替代其他类型页面 |
| `gps_lnav_frame(e,t,options,previous,page4,page5)` | 两个同页号页面必须显式提供；输出5×10字及源数据、末状态和回读星历，检查完整30秒的星历年龄 |
| `gps_lnav_serialize(words)` | 子帧逐行、每字MSB先行，输出0/1 uint8行向量 |
| `gps_lnav_stream(e,t,options,previous,pages4,pages5,first_page,count)` | 各25元素cell页面表；页相位显式输入，每次1–240帧，完整帧检查星历有效期，生成有界位流 |
| `gps_lnav_lookup(stream,signal_time)` | 查询0基导航位号、0/1数据位、+1/−1符号、相对流起点的C/A码周期号和周期内码片位置 |

`previous` 的 bit 2/bit 1 分别为前字 D29*/D30*。每字从 bit 30（MSB）发出；矩阵必须按“子帧→字”顺序遍历，不能用 MATLAB 列优先 `words(:)` 直接拼接，应使用 `gps_lnav_serialize`。

`t` 是 SF1 前沿的 GPST，归一化后必须在 30 秒整帧边界。HOW 标记下一子帧起始时刻，周数字段来自发射周而非星历参考周。编码期间使用完整周数检查星历年龄，HOW 和每个子帧第 10 字都做末位归零。

`options` 必须显式提供 `fit_flag`、`aodo`、`alert`、`anti_spoof`、`integrity`。AODO 是五位广播整数；fit_flag 为 0/1，并检查扩展 IODC 必须使用 1。当前只校验其位宽和 IODC/fit 合法组合，不推断 AODO 对应的实际上传历史，也不实现长期星历切换策略。TLM 消息和保留源位当前取零，终止校验所需的非信息位另行求解。

历史输入示例（在项目根目录，先 `addpath('matlab')`）：

```matlab
all_e = gnss.read_rinex_nav('reference/gps-sdr-sim/brdc0010.22n');
e = all_e(1);
options = struct('fit_flag',0,'aodo',0,'alert',0, ...
                 'anti_spoof',0,'integrity',0);
[words,next,data,back] = gnss.gps_lnav_ephemeris( ...
    e,gnss.gps_time(e.week,e.toe),options,0);
state = gnss.sat_state(back,gnss.gps_time(e.week,e.toe+1));
```

例子只生成子帧片段和轨道状态。不得紧接着循环 SF1–3 冒充连续 LNAV；完整编排使用 `gps_lnav_frame`/`gps_lnav_stream`，并明确提供 SF4/5 内容。

## 页面与有界流约定

`payload` 对应 word 3–10 的24位源数据，不含校验位，含 Data ID/SV ID；word 10 的最后两位输入必须为0，随后由字编码器求解。当前仅支持 Data ID 2（二进制01）。历书页允许其指定的 SV ID 或 dummy ID 0，其他页面必须使用表20-V的指定ID。dummy 的182位正文按§20.3.3.5.1.2交替，验证器接受两种交替初相。

页面记录可编辑，因此 frame/stream 在使用时会重新验证，不把构造记录时的检查当作永久保证。页面的历书轨道、健康、UTC、闰秒、NMCT等语义不由这个结构验证器担保。原编排测试使用合成正文；新语义测试增加独立C和字面位布局对照；不得把测试页面送入实际定位验收。专用语义编码器另有字段、布局及一致性验证，但不保证输入的实际物理有效性。

`pages4`/`pages5` 必须完整提供25个页面，cell索引等于页号；`first_page` 来自调用方，不从 TOW 或 UTC 猜测。页号按25循环，跨GPS周时继续递增。一次调用只使用一份星历，不在内部自动切换过期星历，也不循环旧数据。`stream.bits`/`signs` 中0位映射到+1，1位映射到−1；`end_time` 为排他边界。

时间查询直接接收 `range_model.signal_time`。导航位周期为20 ms，C/A码周期为1 ms；码周期号相对本流起点，码相位范围为[0,1023) chip。仅在浮点GPST表示误差范围内修复毫秒边界，先检查原始时间覆盖范围，不把提前开始或过期查询吸入有效区间，也不把最后一个可表示时刻舍入到排他终点。当前查询用于参考验证，尚未形成逐样本事件队列、时变多普勒模型或多星IQ调度。

## 修订适用性与后续范围

- IRN-003 §20.3.3.3.1.3 修正 URA 名义值表达式；本实现使用上界档映射，不使用名义值表达式。§20.3.3.5.1.1 删除 Data ID 的“唯一有效值”说法；Data ID number 2 对应二进制 `01`，留待 SF4/5 使用。§20.3.4.1 将 30 秒更新边界的表述限定到 Block IIF、GPS III/IIIF 及后续型号；当前 30 秒入口是本接口限制，不宣称覆盖所有卫星型号的切换规则。
- IRN-004 的修改条款集中在 §30.3.3 的 CNAV/民用 ISM，未发现对本轮 LNAV SF1–3 字段布局的修改；本实现不支持 CNAV/ISM。
- LNAV 的 parity、前字 D29*/D30*、数据位反相、HOW 时间和 IODE/IODC 一致性已分别测试，仍需后续完整帧及时间调度验证。
- 子帧 4/5 的页、有效标志、星历/历书/UTC/电离层内容按规范处理；未实现的页不能任意填零后称为完整定位场景。

## 验证状态与下一批测试

| 层次 | 验证内容 | 判定 |
| --- | --- | --- |
| 字段量化 | 已验证正负数、越界、半周角、半 LSB、URA、422 条归档星历回读 | 回读值与广播整数逐字段可追溯 |
| 字校验 | 已验证 232 个独立 C 向量、手工向量、四种前字状态、30 个单比特翻转位置 | 正确字通过，错误字拒绝 |
| 子帧/帧 | SF1–3布局、TLM/HOW、IODE/IODC、fit；50个独立SF4/5字链、25页循环、跨周、分块一致和MSB顺序 | 页面正文的语义仍需单独验证 |
| 起播 | 任意发射时刻、位中间开始、不同星传播延迟、跨缓存块 | 码、符号、导航时间一致 |
| 数值 | 原始与广播量化后轨道差异、伪距/多普勒符号 | 差异归因于明确字段精度，模型不掩盖协议错误 |
| 输出区间 | 明确导航数据有效结束样本、缺符号与过期输入 | 无有效数据时失败，不循环旧电文 |

独立布局对照使用未修改的 GPS-SDR-SIM `eph2sbf`，但明确排除其空白传输周/HOW 和未求解的终止位，并单独验证这些字段。该参考的转换采用截断，适配器对三个角速度测试值使用四分之一 LSB 偏移以避开浮点边界；本项目的最近舍入由字面预期值测试，不用参考截断结果定义量化规则。参考的固定 URA/标志和 SF4/5 不作为真值。

页面字链使用独立C校验器生成50个SF4/5合成参考；26帧流测试覆盖整个25页周期及回绕。测试还覆盖查询前一ULP/终点/终点前一ULP，确认不会越界或丢掉最后有效时刻。

SEM读取及PS C语义页核心已接合，见 `ps-navigation.md`；下一步补剩余SF4页策略、完整C帧/位流，再把信号时间查询与短IQ原语接合，形成多星场景。候选采样率尚需定点/滤波预算；此阶段不冻结 PL ABI、地址或可综合实现。

## 语义页面输入契约

- `[e,header]=read_rinex_nav(path)`保持单输出兼容。header含`schema,version,source_path,ion_alpha,ion_beta,utc,leap_seconds`。可选记录按固定列解析，支持D/d指数；重复、缺失数值、复数和非有限值拒绝。整组缺失保持`[]`；`utc`含`a0,a1,tot,week`，保留完整GPS周。
- `[page,back]=gps_lnav_iono_utc(header,leap,validity)`生成SF4页18。全部头信息和`leap.{week,dn,delta_tlsf}`必须显式提供；没有闰秒变化也如此。week为完整周，dn为1..7；系数按表20-IX/X量化，电离层系数用半圆模型单位，不乘π。back只替换量化后的header字段，保留来源信息。
- `[page,back]=gps_lnav_almanac(a,validity)`生成对应SF4/5历书页。a含`svid,week,toa,ecc,delta_i,omgdot,sqrta,omg0,aop,m0,af0,af1,health`；角度为弧度，delta_i相对0.30π。health为8位。只接收独立历书或显式合成数据，不从广播星历直接截断构造真实历书。
- `[p4,p5]=gps_lnav_health(epoch,health,config,as_flags,validity)`生成页25，epoch为完整GPST历书参考时刻；后三个输入分别为32个6位健康码、配置码0..5、A-S标志0/1。配置0表示无信息，6/7保留且拒绝。不推断真实卫星配置或HOW标志，调用者负责一致的星座策略。
- `[pages4,pages5]=gps_lnav_almanac_pages(almanacs,epoch,health,config,as_flags,validity)`检查唯一SV、共同完整周/toa及健康一致性。8位健康的高3位非零时，6位健康高1位置1，低5位保持。缺失SV要求健康63并使用dummy；存在历书的SV不能同时标记63。只补32个历书槽和两个页25，其他SF4槽保持空，需显式补齐才能进入完整流。

连续系数采用最近舍入、半LSB远离零；toa/tot必须为0..602112内4096秒整数倍，周/天/闰秒必须为整数。角度越界拒绝，不隐式绕回。语义页都携带`validity=struct('start_time',GPST,'end_time',GPST)`，端点需已归一化；这是提供者声明的适用区间，不从参考时刻推断新鲜度。完整参考周与两个端点周差均不超过127，保守避免8位周半周期歧义。frame/stream保留有效期并检查页面实际发送的整个6秒在区间内，页尾等于结束时间允许。编辑页面payload时仍由调用者负责语义，结构校验不等同于语义重新解码。

新回归覆盖32个历书、3个UTC/健康C页面、4种字面布局、头记录缺失/重复及输入/健康/历元/有效期错误。对照直接调用multi-sdr-gps-sim固定版本的未修改C电文核心；单位、健康和默认策略差异见`multi-sdr-reuse.md`。测试输入是合成值，不宣称真实定位场景；传播模型尚未加入电离层/对流层。
