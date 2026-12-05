# Step 3：1 kHz 心电采集滤波、4:1 降采样、DAC 自测与本地声光闭环

> **前置条件**：Step 1 ~ Step 2（RTOS、SDRAM、EEPROM 与 `app_net` 双网通道已联调通过）。  
> **本步目标**：将现有 1 kHz 本地心电工程无缝接入多任务与云端协议栈——保留 **1 kHz 硬件采样** 高精度优势，补齐端侧 **50 Hz IIR 数字陷波**、**SQI 信号质量与心律初筛**、**4:1 均值降采样（250 Hz 上云）**、**受控 DAC 标准心电自测源** 以及 **`PG6/PG7` + `CH455` + 蜂鸣器 + LED + LCD** 本地闭环。

---

## 1. 1 kHz → 250 Hz 心电信号处理流水线（`Task_ECG`）

### 1.1 DMA 半传输/全传输中断驱动（替代轮询）
- 保持 `TIM3`（`PSC=99, ARR=899` → **1 kHz TRGO**）触发 `ADC1_IN12 (PC2)`。
- 将 DMA 缓冲拆为紧凑的 Ping-Pong 通知窗口（例如 `g_adc_dma_buf[400]`，半满 `HT` = 200 点 / 200 ms，全满 `TC` = 200 点 / 200 ms；或保留现有 2000 点循环缓冲供 LCD 直接回看，另用 40 ms / 200 ms 节拍处理增量点，但推荐开启 `HAL_ADC_ConvHalfCpltCallback` / `ConvCpltCallback` 通过 `vTaskNotifyGiveFromISR()` 精确每 40 ms 或 200 ms 唤醒 `Task_ECG`，彻底省去 1 ms 忙轮询）。
- **再次确认中断安全**：`DMA2_Stream0_IRQn` 抢占优先级保持为 `5`（满足 `>= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`）。

### 1.2 1 kHz 域：4 阶巴特沃斯 50 Hz IIR 陷波器（`app_dsp.c`）
- 在 1 kHz 原始采样率下运行 **2 级级联双二阶（Biquad Direct Form I）带阻滤波器**（阻带 48.5 ~ 51.5 Hz，利用 Cortex-M4 硬件单精度 FPU 每点仅需十余条乘加指令）：
  - 当 `app_cfg` 中 `notch_50hz == true` 时：输出限幅回 `0 ~ 4095` 的滤波后样本，同时置位 `ecg_flags |= ECG_FLAG_NOTCH (0x04)`；
  - 当 `notch_50hz == false` 时：旁路输出原始 ADC 样本（但滤波器内部状态仍可后台跟随或切换时用首样本无跳变预热，防止开关瞬间阶跃冲击），清零 `ECG_FLAG_NOTCH`。
- **答辩联动价值**：配合 WebUI 的“前端陷波开关”与频谱卡片，现场可直观演示 **原始含噪流 / 前端 JS 陷波 / STM32 硬件 FPU 端侧陷波** 三态切换对比。

### 1.3 端侧 R 波、SQI 与心律码判定（扩展 `app_hr.c`）
复用现有增量式简化 Pan-Tompkins 算法（1 kHz 域运行，参数完全无需重调），增补以下协议必填指标：
1. **心搏计数与最新 R-R 间期**：每次 `HR_Beat()` 检出有效 R 峰时，`beat_count++`（`uint16_t` 自然回绕），记录最近一次有效 `rr_ms`（`300 ~ 2000 ms`）。
2. **端侧信号质量指数 `sqi`（`0 ~ 100`）**：每 1 s 滑动统计 1000 个采样点：
   - **饱和/脱落惩罚**：统计贴底（`< 30`）或贴顶（`> 4065`）点占比 `sat_ratio`，以及窗内峰峰值 `vpp`（若电极悬空贴轨或极度平坦 `vpp < 60` LSB，直接判导联脱落 `sqi <= 10`）；
   - **基线骤变与工频噪声惩罚**：扣减基线剧烈跳变与非 R 波段高频毛刺能量，映射至 `0 ~ 100`。
3. **心律分类码 `rhythm_code` 与边沿 `EVENT (0x13)` 触发**：
   - `5 = LEAD_OFF`：`sqi < 15` 或超过 `2500 ms` 未检出 R 波且信号饱和/平坦 → 置位 `ECG_FLAG_NO_HR (0x01)`，同时**自动抑制过速/过缓误报警**；
   - 若 `Task_Sensor`（Step 5）当前置位了 `ECG_FLAG_MOTION (0x10)`（剧烈体动伪影），同样**抑制常规心率超限报警**；
   - `2 = TACHY`：有效 `hr > cfg.thr_high`（连续确认 ≥ 3 拍防单拍毛刺）；
   - `3 = BRADY`：有效 `hr < cfg.thr_low`（连续确认 ≥ 3 拍）；
   - `4 = ARRHYTHMIA`：相邻有效 R-R 间期突变幅度 `|rr_curr - rr_prev| / rr_prev > 0.25`（疑似早搏/心律不齐）；
   - `1 = NORMAL`：其余已锁定有效心率状态；`0 = UNKNOWN`：刚上电尚未攒够初始窗口。
   - **状态边沿上报**：每种异常进入（`"state": "on"`）或恢复（`"state": "off"`）时，生成唯一 `event_uid`（`"%s-%04u", boot_id, evt_seq++`）投递 `App_Net_PostEvent()`。

### 1.4 4:1 均值降采样与封包输出（1000 Hz → 250 Hz）
- 每连续 4 个 1 kHz 输出点求算术平均（`(s0 + s1 + s2 + s3 + 2) >> 2`），天然充当一阶抗混叠低通并提升约 6 dB 信噪比，产出 1 个 250 Hz 样本。
- 每攒满 **50 个 250 Hz 样本（严格对应 200 ms）**：
  - `block_seq++`；
  - 若当前 `App_Net_IsOnline()` 为真且实时发送队列未满：调用 `App_Net_PostLive()` 立即发出 `ECG_LIVE (0x10)`；
  - 若当前断网或底层发送拥塞：直接调用 `Drv_SDRAM_PushBlock()` 落入 SDRAM 环形发件箱，一帧不丢。

---

## 2. 受控 DAC 标准心电自测源（`app_dac.h/.c`）

用于脱离人体/信号源时自检软硬件全链路，并响应云端 `CMD(set_dac)`：
- **波形表生成**：使用仓库已有的 [`tools/ecg_to_wavetable.py`](../tools/ecg_to_wavetable.py) 从 MIT-BIH 记录生成 3 拍无缝循环的 `const uint16_t k_mitbih_wave[]`（存片内 Flash 仅占 ~2 KB）。
- **双模式支持**：
  1. **真硬件环回自测**：`TIM6`（360 Hz 触发）+ `DMA1_Stream5` 循环驱动 `PA4 (DAC_OUT1)` 输出 `0.5 ~ 2.8 V` 模拟心电；用杜邦线短接 `JD2` 上的 `PA4` 与 `PC2` 即可测试真实 ADC+DMA 物理通路。
  2. **纯软件信号源注入（免插跳线远程自测）**：当外部已接好心电放大电路不便插拔跳线，而网页端下发 `CMD(set_dac, {"enabled": true})` 时，同时停/启 `DAC` 外设并在 `app_adc` 取样入口切换到片内 1 kHz MIT-BIH 波形发生器，置位 `ecg_flags |= ECG_FLAG_DAC (0x08)`，切回 `false` 即恢复真实 `PC2` 导联信号！

> **硬件安全铁律**：连接第一阶段心电模拟放大板到 `PC2` 之前，**必须拔除 `PA4 - PC2` 短接跳线**，否则运放输出与 STM32 DAC 推挽输出直接顶牛，可能损坏 IO！

---

## 3. 本地人机交互与声光报警闭环（`Task_UI`）

### 3.1 按键分工（`PG6 / PG7` 主用 + `CH455` 快捷扩展）
- **CubeMX 配置**：将 `PG6 (KEY1)`、`PG7 (KEY2)` 配置为 `GPIO_Input`（板载已有 10k 外部上拉，按下为低电平），在 `Task_UI` 中以 20 ms 周期状态机扫描消抖 + 长短按识别：
  - **`KEY1 (PG6)` 长按 ≥ 2.0 s**：触发患者紧急呼救 **SOS**！立即置位 `ECG_FLAG_SOS (0x20)`、启动蜂鸣器最高优急促报警、LED 红闪、LCD 顶部置红提示 `SOS CALLING`，并高优发送 `EVENT(kind="sos", state="on", meta={"trigger":"key1_long"})`。再次长按或收到云端医护确认 `CMD(sos_ack)` 后解除报警，LCD 显示安抚回执（如 `ACK: Nurse`）。
  - **`KEY2 (PG7)` 短按**：
    - 若当前处于本地声光报警态：执行**本地按键消音**（静音 60 s），熄灭蜂鸣器并上报 `EVENT(kind="local_mute", meta={"source":"key2_short"})`；
    - 若当前无活跃报警：触发**患者主观症状打标**，蜂鸣器短滴一声确认并上报 `EVENT(kind="symptom", meta={"note":"患者标记胸闷/心悸"})`（云端自动截取前后共 10 s 心电入库）。
- **保留 `CH455` 4×4 矩阵键盘快捷调试功能**：
  - `K1`：本地一键开关 50 Hz IIR 陷波；
  - `K2`：本地切换真实导联 / DAC 自测模式；
  - `K3`：循环切换网络策略（`auto` / `wifi_only` / `4g_only`）；
  - `K4`：一键本地静音 60 s。

### 3.2 蜂鸣器、LED 与双屏显示
- **无源蜂鸣器（`PB15` → `TIM12_CH2` PWM）**：
  - 封装非阻塞节奏播放器 `App_Buzzer_Play(pattern, duration_ms)`，支持：`short`（按键反馈单滴）、`alert`（过速/过缓双短鸣）、`critical`（SOS/跌倒急促三连鸣）、`page`（响应云端 `CMD(beep)` 寻呼节奏）；受静音倒计时 `mute_until_tick` 统一门控。
- **LED1~4（`PB6 / PB7 / PB14 / PA0`）直观指示**：
  - `LED1 (PB6)`：R 波同步脉动指示灯（每检出一次心跳闪亮 60 ms）；
  - `LED2 (PB7)`：WiFi 主链路在线常亮，重连中慢闪；
  - `LED3 (PB14)`：4G 备链路在线常亮，SDRAM 正在补传时快闪；
  - `LED4 (PA0)`：本地告警 / SOS 激活闪烁。
- **ST7789 LCD 与 CH455 数码管**：
  - LCD 保留流畅向左滚动心电曲线，顶部 `0 ~ 25 px` 空白栏利用起来显示紧凑状态条：`[WIFI/4G] [50Hz/RAW] [SQI] [告警/医护回执提示]`，且改用滤波后/抽取前波形渲染，开/关陷波在板端屏幕同样肉眼可见；
  - 数码管（`app_seg.c`）：正常显示实时心率，导联脱落显示 `LOFF`（或 `---`），SOS 激活交替闪烁 `SOS` 与心率。

---

## 4. 本步验证与交付标准（Definition of Done）

- [ ] 开启 DAC 自测模式，板端 LCD、数码管与 Web 大屏三处心率读数一致（误差 ≤ 1 bpm），波形连续平滑无毛刺。
- [ ] 在测试信号中叠加 50 Hz 正弦干扰（或手捏电极引入工频干扰），通过网页或 `CH455 K1` 开关端侧 50 Hz 陷波，LCD 与 Web 频谱图上的 50 Hz 尖峰同步明显衰减。
- [ ] 悬空 `PC2`（模拟电极脱落），端侧 2 秒内识别 `LEAD_OFF`、数码管提示脱落、Web 大屏收到 `lead_off` 事件且不误报心动过缓。
- [ ] 长按 `PG6 (KEY1)` 触发 SOS → 板端声光告警 + Web 大屏弹出红色急救告警 → 在网页点击“确认告警” → 云端自动下发 `CMD(sos_ack)` → 板端自动停鸣并显示已响应。
