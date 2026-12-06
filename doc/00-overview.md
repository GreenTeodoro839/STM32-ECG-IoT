# ECG-IoT 嵌入式端开发计划总览（`doc/` 索引）

> **课程背景**：《电子学基础 II 实验》第三阶段 —— 物联网多模态心电监护闭环系统  
> **硬件主控**：`STM32F429IGT6`（Cortex-M4F @ 180 MHz，1 MB Flash / 256 KB SRAM，板载 32 MB SDRAM + 24LC02 EEPROM）  
> **协同契约**：设备端通信严格对齐 [`../../Web/PROTOCOL.md`](../../Web/PROTOCOL.md)（PROTOCOL v1），前后端契约见 [`../../Web/API_CONTRACT.md`](../../Web/API_CONTRACT.md)。  
> **推进路线**：**通信与存储底座先行** —— 先立住 FreeRTOS 多任务 + SDRAM 环形发件箱 + 双链路通信框架，再依次合入心电 DSP、华为云合规旁路、板载四传感器融合，最后挂载可选端侧 AI。

---

## 1. 当前进度盘点

| 子系统 | 当前状态 | 说明 |
|---|---|---|
| **云端与 WebUI（`../Web/`）** | **已完成** | FastAPI + `:9000` 二进制 TCP 网关、账号 RBAC、多床位中央站、规则引擎、HTTP 通知、手机端视图 `/#/m/:id` 及 `mock_device.py` 集成测试全部就绪 |
| **固件工程底座（`ECG-IoT/`）** | **已完成** | CMake + GCC 构建链；已启用 FreeRTOS（CMSIS-RTOS v2）并将 HAL 时基迁至 `TIM7`；`delay_init` 已兼容 RTOS |
| **本地心电与显示** | **已完成基础版** | `TIM3` 触发 `ADC1_IN12 (PC2)` 1 kHz 循环 DMA 采样、增量式简化 Pan-Tompkins 心率计算、`ST7789` 240×240 滚动波形、`CH455` 矩阵键盘与数码管心率显示 |
| **SDRAM 与 24LC02** | **基础实现已完成** | SDRAM 上电自检和环形发件箱、EEPROM 双副本配置和 `boot_id` 已实现。详细验收状态见 [Step 1](./step-01-rtos-and-sdram.md#3-本步验证与交付标准definition-of-done) |
| **无线链路** | **已验证板端入网** | HC-25 已通过 `UART7` 入网并检查 DHCP。L610 已通过 `USART1` 验证 AT 收发和 4G 入网，通过电脑串口验证自建 TCP 握手与华为云 MQTT 上报 |
| **L610 硬件链路摸底** | **已完成验证** | 2026-12-04 实测华为云版固件 `16000.1208.00.86.02.02` 下 `AT+HMCON` 与 `AT+MIPOPEN` 可双路并存，5 Hz 波形流连续发送零丢包 |
| **待开发固件模块** | **本计划范围** | `app_net` 双网容灾协议栈、50 Hz 陷波与 4:1 降采样、DAC 受控自测、华为云旁路 + GTTS 语音、四传感器临床融合、（可选）X-CUBE-AI |

> **已明确的架构裁剪决策**：
> - **去除外挂 SPI NOR Flash**：云端数据库作为唯一永久历史源（Single Source of Truth），板载 **32 MB SDRAM** 充当断网在途发件箱（Outbox，可缓存约 18 小时 250 Hz 波形），**24LC02 EEPROM** 存储掉电配置，自检波形表直接作为 `const` 数组存片内 Flash。
> - **传感器聚焦四颗核心器件**：仅接入协议定义的 `MPU6050`、`BMP280`、`AHT10`、`AP3216C`；不启用板载 `AK09915` 磁力计。
> - **移动端方案**：直接复用 `Web/dashboard` 已实现的 `/#/m/:id` 竖屏值班页与免登分享页，不另起微信小程序工程。

---

## 2. 分步计划导航

按“每一层可独立编译、独立上板验证”的原则拆分为 7 个步骤文档：

1. [**Step 1：FreeRTOS 多任务骨架、FMC SDRAM 环形发件箱与 24LC02 配置区**](./step-01-rtos-and-sdram.md)  
   扩充 RTOS 堆与任务划分，配通 32 MB `W9825G6KH-6` SDRAM（避开默认引脚冲突）与 `I2C2` `24LC02` 配置持久化。
2. [**Step 2：`PROTOCOL v1` 编解码与双链路通信底座（`app_net` + WiFi / L610）**](./step-02-net-protocol-and-links.md)  
   实现 15 B 二进制帧封装 + CRC16、DMA+IDLE 串口引擎、WiFi 主链路与 L610 4G 备援驱动、自动切网状态机及 SDRAM 断点续传，先用模拟数据与 `Web/server` 联调跑通。
3. [**Step 3：1 kHz 心电采集滤波、4:1 降采样、DAC 自测与本地声光闭环**](./step-03-ecg-dsp-and-local-ui.md)  
   保持硬件 1 kHz 采样，接入 50 Hz IIR 陷波、SQI 与心律码评估、4 点均值抽取至 250 Hz 上云；恢复 `PA4` DAC 自测源；打通 `PG6/PG7`（SOS/症状/静音）、`CH455`、蜂鸣器与 LED 本地交互闭环。
4. [**Step 4：华为云 IoTDA 合规旁路与 L610 语音报警（课程保底闭环）**](./step-04-huawei-cloud-and-tts.md)  
   在 `Task_L610` 内并入 `AT+HMCON` / `AT+HMPUB` 心率上报、华为云 SMN 短信告警与 `AT+GTTS` 动态中文语音播报。
5. [**Step 5：板载四传感器驱动与临床防误报融合（`Task_Sensor`）**](./step-05-sensors-and-edge-fusion.md)  
   在单一总线看门人任务内驱动 `MPU6050`、`BMP280`、`AP3216C`（`I2C2`）与 `AHT10`（独立软 I2C），完成体动伪影抑制、三阶段跌倒检测、挥手静音与环境热指数评估。
6. [**Step 6：模拟前端联调、端到端压力验收与现场防翻车预案**](./step-06-integration-and-acceptance.md)  
   接入第一阶段模拟心电放大电路，完成全场景闭环测试与答辩现场保底预案准备。
7. [**Step 7（可选进阶）：基于 X-CUBE-AI 的端侧单心拍 1D-CNN 心律失常分类**](./step-07-optional-edge-ai.md)  
   以独立低优任务 `Task_AI` 即插即用挂载 INT8 量化 1D-CNN，复用 `EVENT(arrhythmia)` `meta` 字段上报端侧 AI 识别类别与置信度。

---

## 3. 全局架构与 FreeRTOS 任务划分

```text
[TIM3 1kHz + ADC1 DMA] ──ISR通知──► [Task_ECG (High)]
                                      ├─ 1kHz: 50Hz IIR陷波 + Pan-Tompkins R波/HR/SQI
                                      ├─ 4:1 均值降采样 → 250Hz (每200ms 50点)
                                      └─ 写入 SDRAM 环形队列 / 边沿告警入 q_evt
                                                │
[Task_Sensor (Normal)] ──1Hz遥测/事件───────────┼──► [Task_Net (AboveNormal)]
  (独占 I2C2 + AHT10 + 24LC02)                  │     ├─ 协议组帧 / 解析下行 CMD
                                                │     ├─ WiFi↔4G 防抖容灾状态机
[Task_UI (BelowNormal)] ◄──状态/CMD分发─────────┤     └─ 实时流优先 + SDRAM 穿插续传
  (LCD + CH455 + PG6/PG7 + 蜂鸣器 + LED)        │           │                │
                                                ▼           ▼                ▼
                                         [Task_WiFi]   [Task_L610]    (可选)[Task_AI]
                                         (独占 UART7)  (独占 USART1:   (Low: R峰200点
                                          连自建 :9000   TTS > 备援TCP   1D-CNN 推理)
                                                         > 华为云旁路)
```

### 任务与栈预算总表（`FreeRTOSConfig.h` 建议 `TOTAL_HEAP_SIZE = 65536`）

| 任务名 | CMSIS 优先级 | 建议栈大小 | 核心职责与资源独占边界 |
|---|---|---|---|
| `Task_ECG` | `osPriorityHigh` | `1024 words` (4 KB) | 等 DMA 通知，跑浮点 IIR 陷波、Pan-Tompkins、SQI/心律初筛、4:1 降采样写 SDRAM |
| `Task_Net` | `osPriorityAboveNormal` | `1024 words` (4 KB) | 协议编解码、维护 `boot_id` 会话、PING/PONG 切网决策、SDRAM 补发游标与 `CMD` 分发 |
| `Task_WiFi` | `osPriorityNormal` | `768 words` (3 KB) | **唯一操作 `UART7` + `PF8`**，管理 WiFi 模组 TCP 透传与断电复位自愈 |
| `Task_L610` | `osPriorityNormal` | `1024 words` (4 KB) | **唯一操作 `USART1`**，三信箱优先级仲裁：`GTTS` 语音 > 自建 TCP 备援 > 华为云 `HMPUB` |
| `Task_Sensor` | `osPriorityNormal` | `768 words` (3 KB) | **唯一操作 `I2C2` 与 `AHT10`**，采集解算四颗传感器并承接 `24LC02` 配置读写队列 |
| `Task_UI` | `osPriorityBelowNormal` | `768 words` (3 KB) | **唯一操作 `SPI5` LCD 与 `CH455`**，扫描 `PG6/PG7`、驱动 `PB15` 蜂鸣器与 `LED1~4` |
| `Task_AI`（可选） | `osPriorityLow` | `1024 words` (4 KB) | 后台消费 R 峰 200 点窗口运行 X-CUBE-AI INT8 推理，绝不阻塞实时采样与通信 |

> **中断优先级红线**：`NVIC` 保持 `NVIC_PRIORITYGROUP_4`；凡调用 `FromISR` FreeRTOS API 的中断（`DMA2_Stream0_IRQn`、`USART1_IRQn`、`UART7_IRQn`、`EXTI15_10_IRQn`、`EXTI9_5_IRQn`、`EXTI3_IRQn`），其抢占优先级数值**必须设为 `5 ~ 15`**（严禁设为 `0 ~ 4`）。

---

## 4. 全板外设引脚核对总表（经原理图与教材实测代码交叉核验）

| 功能模块 | 外设 / 总线 | MCU 引脚 | 关键核验说明与避坑要点 |
|---|---|---|---|
| 心电模拟采集 | `ADC1_IN12` + `TIM3` | `PC2`（`JD2` pin 4） | 1 kHz 采样，输入严格限幅 **`0 ~ 3.3 V`** |
| DAC 自测源 | `DAC_OUT1` + `TIM6` | `PA4`（`JD2` pin 12） | 自测时短接 `PA4-PC2`；**接模拟放大板前必须拔掉跳线** |
| TFT 液晶屏 | `SPI5` + GPIO | `PF9` MOSI, `PH6` SCK, `PH7` DC, `PH13` RES | 240×240 ST7789，CS 硬件接地 |
| 矩阵键盘 & 数码管 | 软 I2C + EXTI | `PC14` SCL, `PC15` SDA, `PC13` INT# | CH455H，4×4 快捷键 + 4 位数码管脱机心率显示 |
| 独立按键 | GPIO / EXTI | `PG6` (`KEY1`), `PG7` (`KEY2`) | 外部 10k 上拉，按下为低电平：`KEY1` 长按 SOS，`KEY2` 短按症状/静音 |
| 状态指示灯 | GPIO Output | `PB6` (`LED1`), `PB7` (`LED2`), `PB14` (`LED3`), `PA0` (`LED4`) | 高电平点亮 |
| 无源蜂鸣器 | `TIM12_CH2` PWM | `PB15`（`JD2` pin 19） | PNP 三极管 `MMBT3906` 驱动，输出 2~4 kHz PWM 发声 |
| L610 4G 模组 | `USART1` | `PA9` TX → L610 RX, `PA10` RX ← L610 TX | `JD2` pin 7/5/3（GND 共地），115200 8N1 |
| 板载 WiFi 模组 | `UART7` + GPIO | `PF7` TX, `PF6` RX, `PF8` (`WIFI_EN` 接模组 `RESET`) | **注意**：`PF8` 直连模组 `RESET`（含上拉），正常运行保持高电平，拉低 ≥20 ms 硬件复位 |
| 32 MB SDRAM | `FMC` SDRAM Bank1 | `PF0..5, PF12..15, PG0..2` (A0..12), `PG4..5` (BA0..1), `PD14..15, PD0..1, PE7..15, PD8..10` (D0..15), `PE0..1` (NBL0..1), `PG8` (SDCLK), `PF11` (NRAS), `PG15` (NCAS), **`PH3` (SDNE0)**, **`PH2` (SDCKE0)**, **`PC0` (SDNWE)** | **必改暗坑**：CubeMX 默认把 `SDNE0` 分配在 `PC2`、`SDNWE` 可能分配在 `PH5`，**必须手动指定 `PH3` / `PH2` / `PC0`**，否则直接废掉心电 ADC 或 `I2C2`！ |
| 共享传感器与存储 | 硬件 `I2C2` + EXTI | `PH4` SCL, `PH5` SDA；`PI9` (`MPU6050_INT`), `PA3` (`AP3216_INT`) | 挂载：`24LC02` (`0x50`)、`MPU6050` (`0x68`)、`BMP280` (`0x76`)、`AP3216C` (**真实地址 `0x1E`**，勿信丝印 `0x1F`) |
| 温湿度传感器 | 独立软 I2C | **`PF10` = SDA**, **`PH15` = SCL** | **丝印反标暗坑**：原理图网络标号把 `AHT10` 的 2 脚 SDA 标成了 `AHT10_SCL(PF10)`，以教材实测驱动为准（`PF10` 做双向 SDA、`PH15` 做 SCL），地址 `0x38` |
| 板载调试串口（禁动） | `USART3` | `PB10` TX, `PB11` RX | 直连板载 DAP-Link 虚拟串口，可留作本地 `printf`/日志口，勿挪作外设 |

---

## 5. 推荐目录演进结构（`ECG-IoT/User/`）

保持现有 `User/Inc` + `User/Src` 扁平清爽风格（`CMakeLists.txt` 已通过 `GLOB_RECURSE` 自动收录 `User/Src/*.c`，若新增子目录同步在 `CMakeLists.txt` 补一行即可）：

```text
ECG-IoT/User/
├── Inc/ & Src/
│   ├── app_main.c          # 系统初始化编排与各 RTOS 任务入口分发
│   ├── app_cfg.h/.c        # 全局运行配置影子 + 24LC02 EEPROM 读写校验 (Step 1)
│   ├── drv_sdram.h/.c      # FMC W9825G6KH-6 初始化 + 环形块队列 Outbox (Step 1)
│   ├── net_proto.h/.c      # PROTOCOL v1 15B 帧封装、CRC16 与增量解析器 (Step 2)
│   ├── net_link.h          # WiFi / 4G 统一异步传输抽象接口 (Step 2)
│   ├── drv_at_uart.h/.c    # UART DMA+IDLE 接收与 AT 命令/URC 分离引擎 (Step 2)
│   ├── drv_wifi.h/.c       # UART7 WiFi TCP 驱动与硬件复位自愈 (Step 2)
│   ├── drv_l610.h/.c       # USART1 L610 驱动：TCP + 华为云 HMPUB + GTTS 仲裁 (Step 2 & 4)
│   ├── app_net.h/.c        # 双网防抖切换、PING 保活、SDRAM 续传与 CMD 路由 (Step 2)
│   ├── app_adc.h/.c        # 1 kHz TIM3+ADC1+DMA 双半缓冲采样通知 (Step 3)
│   ├── app_dsp.h/.c        # 50 Hz 4阶 IIR 陷波 + 4:1 降采样 + SQI 评估 (Step 3)
│   ├── app_hr.h/.c         # Pan-Tompkins R波/HR/RR + 端侧心律分类码 (Step 3)
│   ├── app_dac.h/.c        # PA4+TIM6+DMA MIT-BIH 标准心电自测源 (Step 3)
│   ├── app_ui.h/.c         # LCD 状态扩展、数码管、PG6/PG7/CH455、蜂鸣器与 LED (Step 3)
│   ├── app_sensor.h/.c     # I2C2/AHT10 看门人 + 跌倒/体动/环境/挥手静音解算 (Step 5)
│   └── app_ai.h/.c         # (可选) X-CUBE-AI 单心拍 1D-CNN 异步推理封装 (Step 7)
├── LCD/                    # 已有 ST7789 驱动
├── CH455/                  # 已有 CH455 数码管/键盘驱动
└── IIC/                    # 已有 CH455 软 I2C 驱动
```

---

## 6. 四人小队并行分工建议

在 **Step 1 + Step 2 头文件接口（`app_cfg.h`、`drv_sdram.h`、`app_net.h`）敲定后**，4 名成员可零冲突并行推进：

- **成员 A（通信与容灾底座）**：负责 Step 2（`net_proto`、`drv_at_uart`、`drv_wifi`、`drv_l610` TCP 通道、`app_net` 切网与续传），直接与 `Web/server` 联调。
- **成员 B（存储与多传感器融合）**：负责 Step 1（FMC SDRAM、`24LC02` `app_cfg`）与 Step 5（`I2C2` 总线看门人、`MPU6050`/`BMP280`/`AP3216C`/`AHT10` 驱动与跌倒/挥手/环境算法）。
- **成员 C（心电信号链、本地交互与模拟联调）**：负责 Step 3（50 Hz IIR 陷波、SQI/心律、4:1 降采样、DAC 自测、`PG6/PG7`/蜂鸣器/LCD 升级）与第一阶段模拟放大电路联调（Step 6）。
- **成员 D（华为云保底、TTS 语音与端侧 AI / 报告验收）**：负责 Step 4（华为云 IoTDA 接入、SMN 短信规则、`AT+GTTS` 语音合成）及 Step 7（MIT-BIH 1D-CNN 训练量化与 X-CUBE-AI 部署）。
