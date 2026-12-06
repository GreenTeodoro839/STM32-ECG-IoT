# Step 1：FreeRTOS 多任务骨架、FMC SDRAM 环形发件箱与 24LC02 配置区

> **前置条件**：当前 `ECG-IoT` 分支（已启用 FreeRTOS CMSIS-RTOS v2，`SYS` Timebase 已设为 `TIM7`）。  
> **本步目标**：不动无线模组，先把多任务协作骨架、板载 **32 MB SDRAM (`W9825G6KH-6`)** 环形块队列和 **24LC02 EEPROM** 掉电配置影子调通并通过上板自检，为 Step 2 网络层提供现成的缓存与配置接口。

---

## 1. CubeMX 与内核资源调整

### 1.1 FreeRTOS 内核参数（`ECG-IoT.ioc` / `FreeRTOSConfig.h`）
1. **扩大 RTOS 堆空间**：将 `configTOTAL_HEAP_SIZE` 从默认 `15360` 调大至 **`65536`（64 KB）**（STM32F429 拥有 256 KB 片内 SRAM，留 64 KB 给任务栈与队列极其宽裕）。
2. **保留钩子保护**：确认已开启 `configENABLE_FPU = 1`、`configCHECK_FOR_STACK_OVERFLOW = 2`、`configUSE_MALLOC_FAILED_HOOK = 1`。
3. **代码组织约定**：不在 `Core/Src/freertos.c` 堆砌业务逻辑；`MX_FREERTOS_Init()` 或 `App_Main_Init()` 统一调用 `App_RTOS_Start()` 创建各业务队列与任务（参见 [`00-overview.md`](./00-overview.md) 第 3 节任务表）。

### 1.2 开启硬件 `I2C2`（供 24LC02 与后续传感器共用）
- **引脚**：`PH4` → `I2C2_SCL`，`PH5` → `I2C2_SDA`（开漏复用 `GPIO_MODE_AF_OD`，内部/外部上拉）。
- **速率**：`Standard Mode (100 kHz)`（兼顾 24LC02 与同总线 4 颗传感器的稳定性），开启 Analog Filter。
- **总线死锁自愈**：在 `MX_I2C2_Init()` 之前增加一段 **GPIO 模拟 9 个 SCL 时钟脉冲 + STOP 条件** 的解锁函数——防止 MCU 热复位时某颗传感器恰好处在拉低 SDA 发数据的半拍而锁死整条 `I2C2`。

### 1.3 开启 `FMC` 驱动 `W9825G6KH-6`（32 MB SDRAM）

> **头号避坑警告（必查！）**  
> 在 CubeMX 中勾选 `FMC -> SDRAM 1` 时，工具默认极易把片选/时钟使能/写使能分配到冲突引脚，**必须逐一手动核对并固定为原理图实际走线**：
> - `FMC_SDNE0`：**必须选 `PH3`**（默认若落到 `PC2` 会直接覆盖心电 `ADC1_IN12`！）
> - `FMC_SDCKE0`：**必须选 `PH2`**（默认若落到 `PC3` 与排母冲突）
> - `FMC_SDNWE`：**必须选 `PC0`**（默认若落到 `PH5` 会直接废掉 `I2C2_SDA`！）

其余 FMC SDRAM Bank 1 标准引脚核对清单（对应基地址 **`0xC0000000`**）：
- 地址线 13 位：`A0..A5` = `PF0..PF5`，`A6..A9` = `PF12..PF15`，`A10..A12` = `PG0..PG2`
- Bank 地址 2 位：`BA0` = `PG4`，`BA1` = `PG5`
- 数据线 16 位：`D0..D1` = `PD14..PD15`，`D2..D3` = `PD0..PD1`，`D4..D12` = `PE7..PE15`，`D13..D15` = `PD8..PD10`
- 字节掩码与控制：`NBL0..NBL1` = `PE0..PE1`，`SDCLK` = `PG8`，`SDNRAS` = `PF11`，`SDNCAS` = `PG15`

**控制器与时序参数（`HCLK = 180 MHz`，`SDCLK = HCLK / 2 = 90 MHz`，1 周期 ≈ 11.1 ns）**：
- Bank: `SDRAM Bank 1`，Data Width: `16 bits`，Column: `9 bits`，Row: `13 bits`（容量 `4 × 8192 × 512 × 2 B = 32 MB`）
- CAS Latency: `3`（或 `2`），Write Protection: `Disabled`，SDCLK Period: `2 HCLK clock cycles`，Read Burst: `Enabled`，Read Pipe Delay: `1 HCLK`
- Timing（以 SDCLK 周期计）：`LoadToActiveDelay (tMRD) = 2`，`ExitSelfRefreshDelay (tXSR) = 7`，`SelfRefreshTime (tRAS) = 4`，`RowCycleDelay (tRC) = 7`，`WriteRecoveryTime (tWR) = 2`，`RPDelay (tRP) = 2`，`RCDDelay (tRCD) = 2`

---

## 2. 模块设计与数据结构

### 2.1 `drv_sdram.h/.c`：初始化序列与环形块队列（Outbox）

#### （1）JEDEC 上电初始化五步（在 `MX_FMC_Init()` 之后立即执行）
通过 `HAL_SDRAM_SendCommand(&hsdram1, ...)` 依次发送：
1. `FMC_SDRAM_CMD_CLK_ENABLE`（开启时钟）→ 延时 ≥ 1 ms；
2. `FMC_SDRAM_CMD_PALL`（全 Bank 预充电）；
3. `FMC_SDRAM_CMD_AUTOREFRESH_MODE`（连续自动刷新 8 次）；
4. `FMC_SDRAM_CMD_LOAD_MODE`（配置模式寄存器：Burst Length = 1、Sequential、CAS = 3、Write Burst = Single）；
5. `HAL_SDRAM_ProgramRefreshRate(&hsdram1, 683)`（64 ms / 8192 行 × 90 MHz - 20 ≈ `683`）。

#### （2）零碎片定长槽位设计（直接对齐 `ECG_BACKFILL` 需求）
无需修改链接脚本（`.ld`），直接用指针映射外部 SDRAM 地址空间 `0xC0000000`：
- 预留前 `256 KB`（`0xC0000000 ~ 0xC003FFFF`）作为上电读写自检与未来 DSP 临时工作区；
- 将 `0xC0040000` 起的 **`16 MB`**（或全量剩余 `31.75 MB`）划分为定长心电块环形数组：

```c
#pragma pack(push, 1)
typedef struct {
    uint32_t block_seq;       // 开机起单调递增块号
    uint32_t orig_tick_ms;    // 录制完成时刻的 HAL_GetTick()
    uint8_t  hr;              // 当时的端侧心率
    uint8_t  rhythm_code;     // 当时的心律码
    uint8_t  sqi;             // 当时的信号质量 0..100
    uint8_t  ecg_flags;       // 当时的状态标志位
    uint16_t rr_ms;           // 当时的 R-R 间期
    uint16_t beat_count;      // 当时的累计心搏数
    uint16_t sample_count;    // 固定 50 点（200 ms @ 250 Hz）
    uint16_t samples[50];     // 100 字节采样值 (0..4095)
    uint16_t slot_crc16;      // 槽位完整性校验（可选，防硬件位翻转）
    uint16_t reserved;        // 凑齐 120 字节（4 字节对齐，FMC 访问最高效）
} sdram_ecg_slot_t;           // 固定 120 Bytes / 槽
#pragma pack(pop)
```

- **容量核算**：16 MB 可容纳 `139,810` 个槽位（每槽 0.2 s），即连续缓存 **7.7 小时**；若划 31 MB 则超过 **15 小时**。
- **双游标无锁/轻锁管理**：
  - `head`（写入游标）：断网或发送拥塞时由生产端压入最新心电块；若极端情况下队列写满则覆盖最旧块并推进 `tail`；
  - `tail`（待确认游标）：网络恢复后，`Task_Net` 读取 `slots[tail]` 组装 `ECG_BACKFILL (0x11)` 发送，**仅在收到云端 `BACKFILL_ACK (0x91)` 且 `ok == true` 后** 才将 `tail` 前移释放！
- **对外暴露接口**：
  - `bool Drv_SDRAM_InitAndSelfTest(void)`
  - `void Drv_SDRAM_PushBlock(const sdram_ecg_slot_t *slot)`
  - `bool Drv_SDRAM_PeekOldest(sdram_ecg_slot_t *out_slot, uint32_t *remain_after)`
  - `void Drv_SDRAM_AckOldest(uint32_t expected_block_seq)`
  - `uint32_t Drv_SDRAM_GetPendingCount(void)` / `uint32_t Drv_SDRAM_GetUsedKB(void)`（直接喂给 `HELLO` 与 `TELEMETRY`）

---

### 2.2 `app_cfg.h/.c`：24LC02 配置影子与 `boot_id` 生成

24LC02 共 256 字节，I2C 7 位地址为 `0x50`，每页 8 字节。`drv_eeprom` 按页边界拆分写入，并等待每页完成内部写入周期。

| EEPROM 地址 | 内容 |
|---|---|
| `0x00–0xBF` | 自建网关、WiFi 和华为云 IoTDA 的连接参数及 CRC |
| `0xC0–0xDF` | 运行参数副本 A |
| `0xE0–0xFF` | 运行参数副本 B |

- **运行参数**包含 `cfg_ver`、`boot_counter`、心率阈值、陷波开关、跌倒灵敏度、网络策略和环境告警阈值。开机从校验通过的副本中选最近一份，更新时写入另一份并读回检查。首次升级会从旧格式迁移运行参数，写入新位置后再配置连接参数。
- **开机自增 `boot_counter` 并构造 `boot_id`**：读取 STM32 96-bit 唯一芯片 ID（`UID_BASE = 0x1FFF7A10`）与 `boot_counter` 做哈希，格式化为 `"boot-%08lx"` 常驻内存。只要 MCU 未复位，WiFi 与 4G 无论如何切换都携带同一 `boot_id`，触发云端网关的**热切换无感接管**。
- **线程安全访问**：内存中维护一份全局只读快照（用轻量临界区或 Mutex 保护读取）；当收到云端 `CMD(set_cfg)` 时，向 `Task_Sensor`（`I2C2` 看门人）投递异步写盘请求，写盘并读回校验通过后再回复 `CMD_ACK(saved_eeprom=true)`。

---

## 3. 本步验证与交付标准（Definition of Done）

- [x] FreeRTOS 堆扩至 64 KB，心电采集与界面分别迁入 `Task_ECG` 和 `Task_UI`。已上板确认调度器正常启动。
- [x] FMC SDRAM 已接入上电读写自检，定长环形队列已实现 `Push`、`Peek` 和 `Ack`。
- [x] CubeMX 已核对引脚分配。`PC2` 保留给 `ADC1_IN12`，FMC 控制信号分别使用 `PH3`、`PH2`、`PC0`。
- [x] `24LC02` 已接入 `I2C2`。`app_cfg` 实现双副本、CRC16、分页写入及读回校验，并根据开机计数生成 `boot_id`。
- [ ] 重新生成/修改代码后 CMake 零警告编译通过，原 ST7789 波形与心率显示不退化、无 HardFault。
- [ ] **SDRAM 边界测试**：上电向 `0xC0000000`、`0xC0800000`、`0xC1FFFFFC` 写入递增伪随机序列并读回校验 100% 一致；模拟压入 1000 个 `sdram_ecg_slot_t` 再逐个 `Peek` + `Ack`，游标回绕正确。
- [ ] **ADC 无冲突确认**：开启 FMC SDRAM 后，`PC2` 心电采集波形与未开 SDRAM 前完全一致（证明 `PH3/PH2/PC0` 引脚避让生效）。
- [ ] **EEPROM 掉电测试**：写入测试参数（如 `thr_high = 115, cfg_ver = 2`），开发板断电重上电后能准确读回且 CRC16 校验通过，`boot_id` 每次复位单调变化。
