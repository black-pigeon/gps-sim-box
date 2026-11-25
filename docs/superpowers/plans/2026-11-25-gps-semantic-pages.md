# GPS SF4/SF5 正文编码实施计划

> 继续已批准的 T02；按测试驱动流程在现有独立分支实施，结束前独立审查。

**目标：** 提供有明确输入来源、量化回读和有效期的电离层/UTC、历书、健康/配置页面；不自动生成真实星座历书或未来闰秒事件。

**依据：** IS-GPS-200N 图20-1第4/5/8/9页、表20-VI/IX/X、§20.3.3.5；现有 `docs/gps-reference-contract.md`。

## 接口与边界

- `[e,header]=read_rinex_nav(path)` 保持单输出兼容。头信息含 `ion_alpha`、`ion_beta`、`utc.{a0,a1,tot,week}`、`leap_seconds` 和来源路径；缺失可选记录为空，重复/格式错误拒绝。周保留完整值。
- `[page,back]=gps_lnav_iono_utc(header,leap,validity)`：生成 SF4 页18。`leap.{week,dn,delta_tlsf}` 必须显式提供，即使没有闰秒变化。系数按表量化，不添加 π；整数字段必须精确。`validity.{start_time,end_time}` 是调用者声明的数据适用区间，不从归档文件推断。
- `[page,back]=gps_lnav_almanac(a,validity)`：从显式历书数据生成对应的 SF4/5 页。`a` 含 `svid,week,toa,ecc,delta_i,omgdot,sqrta,omg0,aop,m0,af0,af1,health`；角度为弧度，delta_i 相对 0.30π。不从广播星历截断构造历书。
- `[p4,p5]=gps_lnav_health(epoch,health,config,as_flags,validity)`：页25，`epoch.{week,tow}`、32个6位健康码、32个配置码0..5及32个A-S标志。
- `[pages4,pages5]=gps_lnav_almanac_pages(...)`：上述输入加显式历书数组；检查共同周/toa、唯一SV与8/6位健康含义一致；缺失卫星要求健康63并使用dummy。未实现的SF4页保留空，完整流仍要求调用者明确提供。
- 语义页面带适用区间；整帧编码验证页面实际发送的6秒完全落入该区间。8位周字段在整个区间内必须无±128周歧义。适用区间是数据提供者责任，不等同于自动验证物理正确或数据新鲜度。

## 测试与执行

- [x] 为RINEX头信息建立真实归档、缺失、重复、D指数、非法数值测试；先观察缺少第二输出导致失败，再实现。
- [x] 为三种正文建立独立手写整数/位布局向量，覆盖负数、非连续af0、周模256、所有32个槽；先观察接口缺失导致失败，再实现。
- [x] 建立输入边界、健康一致性、共同历书历元、有效期、±128周歧义和完整帧校验回归。
- [x] 运行 `make matlab`、`make test`、`make arm`，更新契约、进度和验证矩阵；独立审查后本地提交，不推送。

所有文件留在gps_sim；不操作硬件或RF，不公开FPGA内容。本步不实现IQ事件调度、多星场景或北斗。

执行结果：三项make命令退出0，独立审查无阻塞发现。按用户补充要求新增固定multi-sdr-gps-sim C核心直接复用，35个页面向量和4种字面布局通过；复用差异见 `../../multi-sdr-reuse.md`。
