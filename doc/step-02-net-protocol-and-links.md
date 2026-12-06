# Step 2：`PROTOCOL v1` 编解码与双链路通信底座（`app_net` + WiFi / L610）

> **前置条件**：Step 1（SDRAM 环形队列与 `app_cfg` 配置模块就绪）；本地或云端已可运行 `Web/server`（监听 `:9000`）。  
> **本步目标**：完整打通 [`Web/PROTOCOL.md`](../../Web/PROTOCOL.md) 二进制帧协议、WiFi 主链路（`UART7`）与 L610 4G 备链路（`USART1`）、同 `boot_id` 自动切网状态机及 SDRAM 断点续传。本步先用模拟数据帧与真实 `Web/server` 联调对账，把通信底座彻底测稳。

---

## 1. 四层通信架构与职责边界

对业务层（心电、传感器、UI）**只暴露唯一的 `app_net.h`**，底层物理串口完全由各自看门人任务隔离：

| 模块文件 | 所属任务 | 核心职责 |
|---|---|---|
| `net_proto.h/.c` | 纯函数库 | 15 B 小端包头封装、`CRC-16/CCITT-FALSE`、抗粘包/断包增量 `FrameParser`、各帧 Payload 编解码（与 [`Web/server/app/protocol.py`](../../Web/server/app/protocol.py) 字节级对齐） |
| `drv_at_uart.h/.c` | 驱动工具层 | 封装 `UART DMA Circular + IDLE 空闲中断` 收包环形缓冲，分离异步 URC 通知与同步 AT 应答等待 |
| `drv_wifi.h/.c` | `Task_WiFi` | 独占 `UART7 (PF7 TX / PF6 RX)` + `PF8 (WIFI_EN/RESET)`，建立到 `:9000` 的 TCP 连接并收发原始二进制帧 |
| `drv_l610.h/.c` | `Task_L610` | 独占 `USART1 (PA9 TX / PA10 RX)`，管理 4G 附着、`AT+MIPOPEN` TCP 二进制收发，并预留 TTS 与华为云信箱槽位 |
| `app_net.h/.c` | `Task_Net` | 握手鉴权（`HELLO`）、2 s `PING/PONG` 探活、WiFi↔4G 防抖切换、实时流优先 + SDRAM `ECG_BACKFILL` 限速续传、下行 `CMD` 派发 |

---

## 2. 协议编解码要点（`net_proto.c`）

严格对照 [`Web/server/app/protocol.py`](../../Web/server/app/protocol.py) 实现，杜绝大小端与对齐偏差：

1. **15 字节统一包头（`#pragma pack(push, 1)`，小端序）**：
   - `magic[2] = {0xAA, 0x55}`，`ver = 1`，`type`（见协议第 3 节），`flags`（`bit0 = 1` 表示当前经 WiFi 发送，`0` 表示经 4G 发送），`uint16_t len`，`uint32_t seq`（传输层每发一帧 +1），`uint32_t tick_ms = HAL_GetTick()`。
   - 尾部追加 2 字节小端 **`CRC-16/CCITT-FALSE`**（`poly = 0x1021, init = 0xFFFF, refin = false, refout = false, xorout = 0x0000`，覆盖前 `15 + len` 字节）。
2. **流式重同步解析器（`NetProto_Feed`）**：
   - TCP 是字节流，云端连发 `HELLO_ACK (0x81)` + `CMD(set_cfg, 0x83)` 时必会出现**两帧粘包**，L610 分片读取时会出现**半包**。
   - 解析器内部维护 `512 ~ 1024 B` 滑动缓冲：搜索 `0xAA 0x55`（若缓冲末尾单留 `0xAA` 则保留 1 字节等下次拼接）→ 检查 `ver == 1`、合法 `type`、`len <= MAX_RX_PAYLOAD` → 收满 `17 + len` 字节后算 CRC16 → 失败则仅丢弃首字节 `0xAA` 重新搜索，成功则回调上层处理。
3. **JSON 负载极简实现（无需引入重型 cJSON）**：
   - 上行 `HELLO`、`TELEMETRY`、`EVENT`、`CMD_ACK` 字段固定，直接用受长度保护的 `snprintf` 拼装（浮点数务必防 `NaN/Inf`，服务端解析器显式拒绝非有限浮点数）；
   - 下行 `HELLO_ACK`、`BACKFILL_ACK`、`CMD` 结构扁平，写 60 行轻量键值提取器（提取 `"ok"`, `"cfg_ver"`, `"batch_id"`, `"cmd_id"`, `"op"` 及 `params` 内字段）即可零 `malloc` 解析。

---

## 3. 双无线模组实操细节与前序暗坑攻克

### 3.1 板载 WiFi 模组（`drv_wifi.c` · `UART7`）
- **CubeMX 配置**：开启 `UART7`（`PF6` RX, `PF7` TX，115200 8N1），开启 `UART7_Rx` DMA（Circular 模式）及 `UART7_IRQn`（抢占优先级设为 `6`）；配置 `PF8` 为推挽输出 `WIFI_RST_N`，默认输出**高电平**。
- **写代码前 3 分钟硬件摸底**：
  - 原理图 M1 标号为 `HC-25`，而部分批次实验板实物焊接的是同封装 **`ESP-12F`**（见开发板教材实物图）。
  - 上电先通过小测试程向 `UART7` 发 `AT\r\n`、`ATI\r\n`、`AT+GMR\r\n` 打印到调试口或 LCD，确认模组具体 AT 指令方言：
    - 若为 **ESP-12F（Espressif AT）**：`AT+CWMODE=1` → `AT+CWJAP="<ssid>","<pwd>"` → `AT+CIPMUX=0` → `AT+CIPMODE=1` → `AT+CIPSTART="TCP","<ip>",9000` → `AT+CIPSEND` 进入**纯二进制透传模式**（退出发 `+++` 并静默 1 s）；查信号切命令模式或建连前读 `AT+CWJAP?` 获取 RSSI。
    - 若为 **HC-25**：按其串口透传/Socket AT 指令配置 STA 连接与目标 TCP `:9000` 透传模式。
- **硬件断电复位自愈**：当连续 3 次建连失败或 AT 无响应时，拉低 `PF8` 50 ms 再拉高，等待模组重启后后台重连，期间绝不影响 4G 主业务。

### 3.2 广和通 L610 4G 模组（`drv_l610.c` · `USART1`）
- **CubeMX 配置**：`USART1`（`PA9` TX, `PA10` RX，115200 8N1）已开启，补齐 `USART1_Rx` DMA（Circular）并确认 `USART1_IRQn` 抢占优先级 ≥ `5`。
- **上行二进制转 Hex 发送（已于 2026-12-04 实测跑通）**：
  - 建连：`AT+MIPCALL=1` 获取 IP 后，执行 `AT+MIPOPEN=1,,"<server_ip>",9000,0`，等待 `+MIPOPEN: 1,1`。
  - 发送：将 `N` 字节二进制帧转为 `2N` 个大写十六进制字符，发送 `AT+MIPSEND=1,"<HEX>"` → 等待 `+MIPSEND: 1,0,<free>` → 发送 `AT+MIPPUSH=1` → 等待 `+MIPPUSH: 1,0`（或开启自动 push / 合并缓冲发送）。
  - 耗时基准：129 字节 `ECG_LIVE` 帧（`15B 头 + 114B 负载 + 2B CRC = 131B`，262 个 Hex 字符）一次 `MIPSEND + MIPPUSH` 约 `140 ms`，5 帧/s（200 ms 周期）刚好跑满且零丢包。
- **下行 TCP 接收**：电脑串口实测当前模组配置直接返回 `+MIPRTCP: 1,0,<HEX>`，本次测试沿用现有 `IPRFMT` 设置。`MIPOPEN` 在 `OK` 之后用 `+MIPOPEN: 1,1` 确认建连，下行数据也可能紧跟在 `MIPPUSH` 的 `OK` 后到达。STM32 端需用持续接收的 DMA 和 URC 分流接住下行字节，解码后交给 `NetProto_Feed()`。
- **缓存模式备选**：收到 `+MIPREAD: 1,<avail>` 时，可在 `Task_L610` 的空闲间隙使用双参数 `AT+MIPREAD=1,<min(avail, 256)>` 读取下行数据。

---

## 4. `Task_Net` 双链路状态机与 SDRAM 断点续传策略

严格遵循 `PROTOCOL.md` 第 5 节时序，杜绝链路临界点反复横跳（Flapping）：

1. **握手与配置同步**：
   - 任一链路 TCP 连通后，5 秒内必发 `HELLO (0x01)`（携带固定 `boot_id`、当前 `net: "wifi"|"4g"`、当前 `cfg_ver` 与 `sdram_pending_blocks`）。
   - 收到 `HELLO_ACK (0x81)` 后进入 `SESSION_ONLINE`；若紧接着收到云端自动补发的 `CMD(set_cfg)`，更新 `app_cfg` 并回 `CMD_ACK (0x03)`。
2. **应用层探活与秒级切备（WiFi → 4G）**：
   - 正常态每 **2 s** 发送 `PING (0x02)`，记录 `PONG (0x82)` RTT。
   - 若 `net_policy == "auto"`，当 **连续 3 s 未收到 `PONG`** 或 `drv_wifi` 报告断连时：
     - 立即切入断网缓冲态：所有新产生的 `ECG_LIVE` 块直接压入 `Drv_SDRAM_PushBlock()`，`block_seq` 连续不断号；
     - 唤醒/切换至 `Task_L610` 建立 `:9000` 连接并发送同 `boot_id` 的 `HELLO(net="4g")`；
     - 收到 `HELLO_ACK` 后，上报一条 `EVENT(kind="net_switch", from="wifi", to="4g", switch_ms=...)`，立即恢复 5 Hz 实时流。
3. **迟滞防抖回切（4G → WiFi）**：
   - 处于 4G 备援态时，`Task_WiFi` 在后台重连 WiFi AP（此时暂不抢占云端会话，或仅测通本地网关后待命）；
   - 仅当 WiFi 物理连接连续稳定 **≥ 10~15 s** 后，才由 WiFi 通道发起 `HELLO(同 boot_id, net="wifi")`。云端 `gateway.py` 检测到同 `boot_id` 新连接会自动热接管会话并关闭旧 4G 连接，实现**零丢点平滑回切**。
4. **实时优先、历史填坑（SDRAM Autonomous Drain）**：
   - 只要 `Drv_SDRAM_GetPendingCount() > 0`，实时 `ECG_LIVE` 帧的 `ecg_flags` 自动置位 `ECG_FLAG_SDRAM_PENDING (0x40)`；
   - **限速穿插规则**：永远优先发送当前 200 ms 的 `ECG_LIVE`；在两个实时帧之间的空闲窗口，每次仅发送 **1 块** `ECG_BACKFILL (0x11)`（WiFi 下约 3~4 块/s；4G 下因 AT 耗时较长，可每 1 s 穿插 1 块或将相邻 2~3 个槽合并为一帧 150 点发送，显著摊薄 AT 往返开销！）；
   - 采用停等确认（Stop-and-Wait）：发出 `batch_id` 后等 `BACKFILL_ACK (0x91)`（超时 2 s 未回则重发同一块且保持 `batch_id` 不变），确认后调用 `Drv_SDRAM_AckOldest()` 释放槽位。

---

## 5. 本步验证与交付标准（Definition of Done）

### L610 握手与探活联调

连接配置从板载 24LC02 加载。`0x00–0xBF` 存自建网关、HC-25 WiFi 和 IoTDA 的连接参数及 CRC，`0xC0–0xFF` 存两份运行参数及启动计数。WiFi 和自建网关在启动时读取连接配置，IoTDA 参数供 Step 4 使用。

调试时可查看 `s_net.state` 是否进入 `NET_ONLINE`，以及 `s_net.rtt_ms` 是否随匹配的 PONG 更新。L610 当前通过 USART1 中断持续接收 `+MIPRTCP: 1,0,<HEX>`。

- [x] 板载 HC-25 已通过 `UART7` 进入本地命令模式，完成 WiFi 入网并检查 DHCP 地址。
- [x] L610 AT 驱动已通过 STM32 `USART1` 实测。FreeRTOS 测试任务读取模组版本、SIM、信号和注册状态，并验证 PDP 激活、获取 IP 和释放。
- [x] L610 经电脑串口完成自建 TCP 网关 `HELLO` 握手，从 `+MIPRTCP` 解出 `HELLO_ACK` 和 `CMD(set_cfg)`，两帧 CRC 校验通过。同一模组的华为云 MQTT 连接与 90 bpm 模拟心率上报也通过了电脑串口验证。
- [ ] STM32 端接入持续接收、URC 分流与 TCP 收发，通过 L610 完成网关握手和探活。
- [ ] 启动本地或服务器 `Web/server` 与 `Web/dashboard`，STM32 发送模拟正弦/锯齿 `ECG_LIVE` 帧，Web 大屏成功上线显示 `ecg-01` 实时波形，CRC 错误计数为 `0`。
- [ ] **下行控制联调**：在 Web 大屏修改心率报警阈值、点击静音或切换网络策略，STM32 收到 `CMD (0x83)`、写入 `24LC02` 并回传 `CMD_ACK (0x03)`，网页端配置影子状态变为“已同步”。
- [ ] **拔热点容灾测试**：关闭手机/路由器 WiFi 热点 → 3 秒内自动切至 L610 4G，Web 顶栏链路徽章由 `WiFi` 变为 `4G`，事件列表出现 `net_switch` 记录；重开热点稳定 10 秒后平滑切回 `WiFi`。
- [ ] **全断网续传测试**：设为 `wifi_only` 后关闭热点断网 15 秒（期间产生 75 块模拟波形存入 SDRAM），重开热点后实时波形立即恢复，同时后台进度条自动将 75 块 `ECG_BACKFILL` 补传完毕，历史曲线无缺口。
