# ECG-IoT — 多模态物联网心电监护终端固件

基于 **STM32F429IGT6 + FreeRTOS** 的端云协同心电监护系统嵌入式端固件（《电子学基础 II 实验》第三阶段）。  
配套云端网关与多床位监护 WebUI 位于同级仓库 [`../Web/`](../Web/)，端云二进制通信契约见 [`../Web/PROTOCOL.md`](../Web/PROTOCOL.md)。

---

## 核心特性

- **实时心电采集与边缘 DSP**：`TIM3` 触发 `ADC1_IN12` 1 kHz 零抖动 DMA 采样，本地运行 50 Hz 4 阶 IIR 数字陷波、简化 Pan-Tompkins R 波检测、SQI 信号质量评估与心律初筛，4:1 均值降采样至 250 Hz 封装上云；内置 MIT-BIH `DAC` 自测源。
- **WiFi / 4G 双链路热备容灾**：板载 WiFi（`UART7`）低延迟主通道 + 广和通 `L610` 4G（`USART1`）备援通道自动防抖切换（同 `boot_id` 云端无感热接管），同时保留华为云 IoTDA 合规上报旁路与 `AT+GTTS` 中文动态语音播报。
- **零重叠三级存储**：板载 **32 MB SDRAM (`W9825G6KH-6`)** 充当断网在途环形发件箱（可缓存 >7 小时连续波形，联网后实时流优先、空闲穿插 `ECG_BACKFILL` 续传）；**24LC02 EEPROM** 掉电持久化配置影子与 `cfg_ver`；云端作为唯一历史数据库。
- **多传感器临床防误报融合**：单看门人任务串行调度 `MPU6050`（体动伪影抑制 + 三阶段跌倒检测）、`BMP280`（气压趋势与高度辅助）、`AHT10`（温湿度与热指数）、`AP3216C`（夜间调光 + 无接触挥手消音）。
- **完整本地脱机交互**：`ST7789` 240×240 实时滚动波形、`CH455` 数码管与矩阵快捷键、`PG6/PG7`（SOS 长按急呼 / 症状打标）、无源蜂鸣器与状态灯，无上位机亦可独立运行。

---

## 目录结构

```text
ECG-IoT/
├── Core/                   # STM32CubeMX 生成的内核与外设初始化代码
├── Drivers/                # STM32F4xx HAL 库与 CMSIS 驱动
├── Middlewares/            # FreeRTOS (CMSIS-RTOS v2) 及可选 X-CUBE-AI 运行时
├── User/                   # 业务应用与板载外设驱动
│   ├── Inc/ & Src/         # 模块化业务代码 (app_main, app_adc, app_hr, app_lcd, app_net, ...)
│   ├── LCD/                # ST7789 SPI 显示驱动
│   ├── CH455/              # 数码管与 4×4 矩阵键盘驱动
│   └── IIC/                # 软件 I2C 基础驱动
├── tools/                  # 辅助脚本（如 MIT-BIH 波形表生成 ecg_to_wavetable.py）
├── doc/                    # 分步开发计划书与架构设计文档
├── ECG-IoT.ioc             # STM32CubeMX 工程配置文件
├── CMakeLists.txt          # CMake 构建入口（自动生成 .elf 与 .bin）
└── CMakePresets.json       # Ninja + arm-none-eabi-gcc 构建预设
```

---

## 关键硬件引脚速查

> 完整引脚表与防冲突暗坑说明请务必先阅读 [`doc/00-overview.md`](./doc/00-overview.md)。

| 模块 | 外设 / 引脚 | 备注 |
|---|---|---|
| 心电模拟输入 | `PC2` (`ADC1_IN12`, `JD2` pin 4) | **输入严格限制在 `0 ~ 3.3 V`** |
| DAC 自测输出 | `PA4` (`DAC_OUT1`, `JD2` pin 12) | 接外部模拟放大板前**必须拔掉 `PA4-PC2` 跳线** |
| L610 4G 模组 | `PA9` (`USART1_TX`), `PA10` (`USART1_RX`) | `JD2` pin 7 / pin 5，与 `JD2` pin 3 共地，115200 8N1 |
| 板载 WiFi | `PF7` (`UART7_TX`), `PF6` (`UART7_RX`), `PF8` (`RESET`) | `PF8` 常态拉高，拉低 ≥20 ms 硬件复位 |
| ST7789 LCD | `PF9` MOSI, `PH6` SCK, `PH7` DC, `PH13` RES | `SPI5` 240×240 |
| CH455 键盘/数码管 | `PC14` SCL, `PC15` SDA, `PC13` INT# | 4 位数码管 + 4×4 快捷键 |
| 独立按键 / 声光 | `PG6` (`KEY1`), `PG7` (`KEY2`), `PB15` 蜂鸣器, `PB6/PB7/PB14/PA0` LED | `KEY1` 长按 SOS，`KEY2` 短按症状/消音 |
| 32 MB SDRAM | `FMC` Bank1 (`0xC0000000`) | CubeMX 中务必手动确认 `SDNE0=PH3`、`SDCKE0=PH2`、`SDNWE=PC0` |
| 传感器与 EEPROM | `I2C2` (`PH4` SCL, `PH5` SDA) + `AHT10` (`PF10` SDA, `PH15` SCL) | `24LC02(0x50)`、`MPU6050(0x68)`、`BMP280(0x76)`、`AP3216C(0x1E)` |

---

## 编译与烧录

### 环境依赖
- `arm-none-eabi-gcc` 工具链、`CMake >= 3.22`、`Ninja`
- 烧录调试器：板载 DAP-Link / ST-LINK（支持 Keil / STM32CubeProgrammer / `pyocd`）

### 命令行构建
```powershell
cd ECG-IoT
cmake --preset Debug
cmake --build --preset Debug
```
编译产物位于 `build/Debug/ECG-IoT.elf` 与 `build/Debug/ECG-IoT.bin`。

### 使用 pyOCD 烧录示例
```powershell
..\.venv\Scripts\pyocd.exe flash -t stm32f429igtx build\Debug\ECG-IoT.bin -a 0x08000000
```

---

## 开发路线图（`doc/`）

固件后续实施按“通信与存储底座先行”拆分为 7 个独立步骤：

- [`doc/00-overview.md`](./doc/00-overview.md) — 全局架构、RTOS 任务预算、全板引脚核对表与团队分工
- [`doc/step-01-rtos-and-sdram.md`](./doc/step-01-rtos-and-sdram.md) — Step 1：FreeRTOS 骨架、32 MB SDRAM 环形发件箱与 24LC02 配置区
- [`doc/step-02-net-protocol-and-links.md`](./doc/step-02-net-protocol-and-links.md) — Step 2：`PROTOCOL v1` 编解码与 WiFi/L610 双链路容灾续传
- [`doc/step-03-ecg-dsp-and-local-ui.md`](./doc/step-03-ecg-dsp-and-local-ui.md) — Step 3：1 kHz 采样滤波、4:1 降采样、DAC 自测与本地声光闭环
- [`doc/step-04-huawei-cloud-and-tts.md`](./doc/step-04-huawei-cloud-and-tts.md) — Step 4：华为云 IoTDA 合规旁路与 L610 动态中文语音播报
- [`doc/step-05-sensors-and-edge-fusion.md`](./doc/step-05-sensors-and-edge-fusion.md) — Step 5：板载四传感器驱动与临床防误报融合
- [`doc/step-06-integration-and-acceptance.md`](./doc/step-06-integration-and-acceptance.md) — Step 6：模拟前端联调、端到端验收矩阵与答辩防翻车预案
- [`doc/step-07-optional-edge-ai.md`](./doc/step-07-optional-edge-ai.md) — Step 7（可选进阶）：X-CUBE-AI 单心拍 1D-CNN 心律失常分类

---

## 配套云端与联调（`../Web/`）

在真机固件开发期间，可直接使用 [`../Web/server/tools/mock_device.py`](../Web/server/tools/mock_device.py) 启动虚拟床位对账协议与前端交互；详细部署与接口说明见 [`../Web/server/README.md`](../Web/server/README.md) 与 [`../Web/API_CONTRACT.md`](../Web/API_CONTRACT.md)。

> **声明**：本项目仅用于高校电子与嵌入式课程实验教学演示，非医疗器械，不用于临床诊断。
