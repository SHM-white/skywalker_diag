# SirinLink V2 桌面诊断子集

本文约定与本工程的 `src/protocol/` 和模拟设备实现配套。除非特别注明，响应表只描述去掉外层 `status` 的业务正文。所有整数字段及浮点位模式均按小端序传输。索引来自当前设备，不能把列表行号当成协议索引。

## 1. 线帧和增量解码

线帧为 `00 | COBS(raw) | 00`。两个相邻帧之间允许连续出现多个零字节。

| raw 偏移 | 长度 | 字段 | 约束 |
| --- | ---: | --- | --- |
| 0 | 1 | magic | `0xA5` |
| 1 | 1 | version | `2` |
| 2 | 1 | kind | `0` 请求，`1` 响应，`2` 事件 |
| 3 | 1 | flags | bit 0 为 MORE，其他位为 0 |
| 4 | 1 | service | 本项目只发 `00`、`02`、`04` |
| 5 | 1 | message | 由服务决定 |
| 6 | 2 | payload_size | 0 至 480，包含响应的状态前缀 |
| 8 | 4 | sequence | 请求按会话间连续自增的无符号 32 位计数器分配 |
| 12 | N | payload | 响应前两字节为 `status:u16` |
| 12 + N | 4 | crc32 | 覆盖前 12 + N 字节 |

`raw` 至多 496 B，COBS 段至多 498 B，加两个定界符共 500 B。CRC 采用与 `zlib.crc32` 相同的 CRC-32/ISO-HDLC，初值及最终异或值均为 `0xFFFFFFFF`，逐字节反射计算，多项式的反射形式为 `0xEDB88320`，正常形式为 `0x04C11DB7`。规范参考值为 ASCII `123456789` 对应 `0xCBF43926`。

`FrameDecoder::feed` 的状态跨读操作保留。首次定界前忽略噪声，两个定界符之间的非空段独立解码。第 499 个非零字节触发超长丢弃，直到下个零字节才重新收集。坏 COBS、头部错误、长度错误、过短响应和 CRC 错误都丢弃整帧。单次读操作可以产生零帧、一帧或多帧。解码后的完整帧还要经过业务层的边界、类型、哈希与计数校验。

## 2. 响应和请求生命周期

| status | 名称 | 含义 |
| --- | --- | --- |
| `0x0000` | OK | 成功 |
| `0x0001` | ACCEPTED | 已接收，继续等同一请求的最终响应 |
| `0x0101` | BAD_LENGTH | 长度不符 |
| `0x0102` | BAD_KIND | 错误帧类别 |
| `0x0103` | BAD_FLAGS | 标志无效 |
| `0x0104` | UNSUPPORTED_SERVICE | 不支持此服务 |
| `0x0105` | UNSUPPORTED_MESSAGE | 不支持此消息 |
| `0x0106` | BUSY | 设备忙 |
| `0x0107` | CONFLICT | 目录、布局或缓存冲突 |
| `0x0108` | INVALID_ARGUMENT | 参数无效 |
| `0x0109` | NOT_FOUND | 条目不存在 |
| `0x010A` | TYPE_MISMATCH | 类型不符 |
| `0x010B` | OUT_OF_RANGE | 超出范围 |
| `0x010C` | STORAGE_ERROR | 存储错误 |
| `0x010D` | CALIBRATION_ERROR | 校准错误 |
| `0x01FF` | INTERNAL_ERROR | 设备内部错误 |

1. 请求入队时分配 `sequence`，发送时写入 pending 表。设备有一个发送槽，主机同一时间只让一个请求在途。接收事件和排队发送可同时进行。
2. 只有 `kind=RESPONSE` 且 `service/message/sequence` 三项相同的帧可以匹配请求。错误状态保留业务正文，以便提取 WRITE 的失败项。
3. 普通请求首次发出约 450 ms 仍无响应时，重发同一帧一次，总等待预算约 1 s。收到首个 ACCEPTED 后停止重发，从该时刻再等 1 s。重复 ACCEPTED 不延长截止时间。
4. DATA_V2 只走事件分支，外层事件序号与请求序号互不影响。链路序号缺口按通过校验的 DATA_V2 外层事件序号计算。
5. 传输失败、握手失败、目录失配或连续三次未收到有效 QoS 会触发重连。间隔依次为 1、2、4、8 秒，之后保持 8 秒。主动断开会停止重连。设备明确回复 QoS 消息不受支持时允许继续使用其他功能。
6. 新会话清空半帧、pending、序号基线、当前值和曲线，按 `HELLO → LIST_V2 → 用新 catalog_hash 恢复订阅` 建立数据流。旧会话录制到此结束。术语“恢复”指按变量名在新目录中重新查找索引，找不到的条目不会发送。

## 3. SYSTEM · `0x00`

| message | 请求 | 成功响应 |
| --- | --- | --- |
| `01 HELLO` | 空 | `version:u8=2, qos_count:u8=0, max_payload:u16=480, caps:u32=0x3F, tx_slots:u8=1, request_cache:u8=4, options:u16=0x000F`，共 12 B |
| `02 QOS_GET` | 空 | 16 B 基础正文依次为 `rx_frames, rx_errors, tx_frames, tx_drops`，32 B 扩展正文再追加 `tx_queue_drops, uart_tx_errors, uart_tx_aborts, uart_tx_completed`，均为 u32 |
| `03 QOS_RESET` | 空 | 空，清除设备计数 |
| `04 ECHO` | 任意字节 | 原样回显。为给状态留 2 B，最多发送 478 B |

连接就绪且请求队列空闲时约每 2 秒读取一次设备 QoS。主机兼容旧固件的 16 B 正文，扩展计数默认为 0，仅在正文至少 32 B 时标记 `hasExtended=true`。主机统计与设备计数分别维护。清零 QoS 不会清空主机的 CRC、COBS、重试或序号缺口统计。

## 4. 公共编码与分页

| type | 线类型 | 字节 | 说明 |
| ---: | --- | ---: | --- |
| 1 | f32 | 4 | IEEE 754 binary32，按位转换 |
| 2 | i32 | 4 | 有符号整数 |
| 3 | u32 | 4 | 无符号整数 |
| 4 | bool | 1 | 只允许 0、1 |

名称与单位用 UTF-8，长度为字节数，不含结尾零。本实现要求名称非空且在各自目录内唯一，名称和单位不含 NUL 或换行。

LIST_V2、SCHEMA、STABLE_IDS 请求都为 `cursor:u16, limit:u8`。第一次 cursor 为 0，主机请求上限为 16。共用响应头为 `hash:u32, total:u16, next:u16, count:u8`。后面紧跟 count 项，LIST_V2 使用 catalog_hash，其他两种使用 layout_hash。

- `next != 0xFFFF` 时 MORE 必须置位，用返回的 next 请求下一页。游标按设备返回值原样使用。
- `next == 0xFFFF` 时 MORE 必须清零。累计条目数必须等于 total。
- 跨页 hash 和 total 保持一致。非末页必须有进展，游标、条目索引与名称不得重复。校验不通过时废弃该次分页结果，界面不发布半份目录。

## 5. CONFIG · `0x02`

| message | 布局 |
| --- | --- |
| `01 SCHEMA` | 分页。单项为 `index:u16, type:u8, registered:u8, value_size:u8, name_len:u8, name, default, min, max`，末三项按 type 编码 |
| `02 READ` | 请求 `count:u8, index[count]:u16`。响应 `layout_hash:u32, count:u8`，其后每项为 `index:u16, type:u8, size:u8, value` |
| `03 WRITE` | 请求 `layout_hash:u32, count:u8`，其后每项布局与 READ 响应单项相同。响应 `layout_hash:u32, count:u8, failed_item:u8, status:u8, reserved:u8=0` |
| `04 SAVE`、`05 LOAD` | 不支持。模拟设备返回 `UNSUPPORTED_MESSAGE`，上位机不发送 |
| `06 STATE` | 请求为空，响应为下表的 32 B |
| `07 IDENTITY` | 请求为空，响应 `version:u8=1, valid:u8, storage_status:u16, revision:u32, serial[20]`，共 28 B |
| `08 STABLE_IDS` | 分页。单项为 `index:u16, stable_id:u32` |

STATE 的字段顺序如下。

| 偏移 | 字段 |
| ---: | --- |
| 0 | `version:u8=1, flags:u8, compatibility_version:u16` |
| 4 | `application_id:u32, generation:u32, saved_generation:u32, storage_revision:u32` |
| 20 | `last_load:u16, last_save:u16, loaded:u16, defaulted:u16, ignored:u16, count:u16` |

WRITE 的外层状态是 u16，成功正文内另有 u8 结果。无具体失败项时 `failed_item=0xFF`，其他值是请求批次内从零开始的位置。主机先验证注册状态、类型和上下限，再按最坏每项 8 B 的大小限制批次为 59 项。WRITE 不拆批，模拟设备先在副本中验证，再一次性提交。成功后主机重新 READ 并刷新 STATE。超时只说明没有拿到确认，需通过设备回读判断实际值。

| 模拟设备参数 | 类型 | 默认 | 范围 |
| --- | --- | ---: | --- |
| `diag.mode` | u32 | 3 | 0 为 vofa，1 为 log，2 为 off，3 为 sirinlink |
| `diag.period_ms` | u32 | 20 | 5 至 1000 ms |

模拟设备只保存会话内参数值。它在切换模式后继续应答 SirinLink，方便演示。遥测采样频率始终来自 SUBSCRIBE_V2。

## 6. TELEMETRY SOURCE V2 · `0x04`

| message | 布局 |
| --- | --- |
| `10 LIST_V2` | 分页。单项 `index:u16, type:u8, value_size:u8, max_hz:u16, current_hz:u16, subscription_version:u8, name_len:u8, unit_len:u8, name, unit` |
| `11 SUBSCRIBE_V2` | 请求 `catalog_hash:u32, count:u8`，每项 `index:u16, rate_hz:u16`。成功正文 `catalog_hash:u32, active_count:u8, total_rate_hz:u16` |
| `12 DATA_V2` | 只作为 EVENT 接收，见下表 |
| `13 CANCEL_V2` | 请求 `catalog_hash:u32, count:u8, index[count]:u16` |
| `14 CANCEL_ALL_V2` | 请求 `catalog_hash:u32` |

主机要求每路频率在 5 至 1000 Hz 之间，按 5 Hz 递增，不超过该变量的 max_hz，所有订阅的总量不超过 8000 标量/秒。每个 SUBSCRIBE 请求的条目上限为 `floor((480 - 5) / 4) = 118`。mock 以收到的批次更新现有订阅，整批校验失败则不提交。

界面维护目标集合与设备确认集合。取消选中一部分条目后，主机先 CANCEL 被移除的索引，再一次 SUBSCRIBE 目标集合。清空全部时只发 CANCEL_ALL。两个请求之间没有跨消息事务。若后一个请求失败，主机会重新 LIST 以显示实际生效的订阅，并保留目标草稿。取消成功只要求外层状态为 OK。

DATA_V2 的 payload 没有响应状态前缀。

| 相对位置 | 字段 |
| --- | --- |
| 包头 0 至 15 | `catalog_hash:u32, encode_time_us:u64, count:u8, reserved[3]=0` |
| 重复 count 次 | `index:u16, type:u8, valid:u8, sequence:u32, sample_time_us:u64, value` |

每包至多 16 项，最大 336 B。所有条目先完成边界、保留位、类型与目录检查，再交给模型。`valid=0` 时仍记录线上携带的值、序号和设备时间，数值面板显示“无效”，曲线在此断开。订阅频率改变时重建对应通道的采样间隔基线。

首个通过校验的 DATA_V2 事件建立序号基线。后续事件用外层帧头的 `sequence` 减去基线，按 u32 回绕计算差值 `d`。当 `1 ≤ d < 0x80000000` 时，累计 `d - 1` 个缺失事件并推进基线。`d = 0` 计为重复，`d ≥ 0x80000000` 计为乱序，两者均不改变基线或缺口数。订阅频率低于发布频率时，变量自己的样本序号会自然跳号，因此不参与链路缺口统计。

## 7. 录制和回放契约

每次录制建立一个独立子目录。所有文本均为 UTF-8。CSV 表头和列顺序固定。

```csv
host_time_us,elapsed_us,sample_time_us,sequence,index,name,unit,type,max_hz,rate_hz,valid,value
```

| 列 | 语义 |
| --- | --- |
| `host_time_us` | 会话起点的 UTC Unix 时间加单调时钟增量，单位 µs。采集过程中系统校时不会令时间轴倒退 |
| `elapsed_us` | 从按下开始录制对应的 I/O 边界起算的单调接收时间，单位 µs，回放使用这一列 |
| `sample_time_us` | 设备发送的原始 u64 采样时刻 |
| `sequence` | 该变量在设备上的 u32 样本序号 |
| `index, name, unit, type` | 当前目录条目。类型字符串为 f32、i32、u32 或 bool |
| `max_hz, rate_hz` | 目录频率上限和主机已知的生效频率 |
| `valid, value` | 有效位与线上数值，布尔值写作 0 或 1 |

每行只描述一个标量，允许同一包内多行拥有相同的接收时间。各通道独立采样，缺少的样本不插值。包含逗号或双引号的名称、单位使用双引号包裹，内部双引号成对转义。数值采用小数点，f32 输出至多 9 位有效数字。受主机接收调度和串口批量交付影响，接收时刻与设备采样时刻可能不同。

- `rx.bin` 按接收顺序原样写入本次录制期间的所有 RX 字节，包括坏帧、事件、响应及起止边界的片段。无文件头，不包含主机 TX。
- `metadata.json` 包含格式版本、设备、端口、序列号十六进制、UTC 起点、目录、订阅变化、行数、文件大小和结束原因。建档时 state 为 `recording`，正常收尾为 `closed`，报告写入或连接错误时为 `error`。异常退出时元数据可能仍为初始状态。
- 回放只需 CSV。索引线程逐行检查列数、数值、时间顺序和变量定义，保存稀疏文件偏移与各通道历史值。定位时从目标前 60 秒附近的检查点重建窗口。回放仅复用解码后的样本接口，不向设备发请求。
- 串口、模拟器和回放都实现 Transport。前两者依靠 readyRead 传递线字节，回放直接发布 CSV 中已有的带时间戳样本。
