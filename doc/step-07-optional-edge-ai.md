# Step 7（可选进阶）：基于 X-CUBE-AI 的端侧单心拍 1D-CNN 心律失常分类

> **前置条件**：Step 1 ~ Step 6 主干全部跑通并已打保底 Tag（`v2.0-release`）。建议在独立分支 `feat/edge-ai` 上实施，跑稳后再合入主干。  
> **本步目标**：利用 `STM32F429IGT6` 的硬件 FPU 与 Cortex-M4 DSP SIMD 指令（CMSIS-NN），在单片机本地运行 **INT8 全整数量化 1D-CNN 神经网络**，对每一个检出的 R 峰心拍做形态学分类，并通过**零协议破坏**方式上报至现有 Web 大屏展示。

---

## 1. 为什么选“单心拍 1D-CNN”而不是端侧测心率？

- 传统阈值算法（Step 3）算 R-R 间期、过速/过缓已经足够精准，用神经网络算心率属于算力浪费；
- 而区分 **正常窦性心搏（N）**、**室性早搏（V / PVC，QRS 宽大畸形）**、**室上性早搏（S / PAC）**、**融合波（F）** 与 **伪影噪声（Q）** 强依赖 P-QRS-T 波形形态，正是轻量级 1D-CNN 最擅长且传统 `if-else` 极难写准的高含金量场景；
- **极低算力占用**：只在每次检出 R 峰时推理 1 次（每秒仅 `1 ~ 2` 次），单次 INT8 推理仅需 **`3 ~ 8 ms`**，CPU 占空比不到 **`1%`**！

---

## 2. PC 端轻量化模型训练与量化流水线（`tools/train_ecg_cnn.py`）

1. **输入张量对齐硬件规格**：
   - 采样率对齐 Step 3 的 **`250 Hz`**（将 MIT-BIH 原始 360 Hz 记录重采样至 250 Hz）；
   - 以每个 R 峰为中心，截取 **前 `80` 点（`0.32 s`）+ 后 `120` 点（`0.48 s`）= 共 `200` 点（`0.80 s`）**，形状为 `(1, 200, 1)`；
   - **心拍内 Z-Score / Min-Max 归一化**：在 200 点窗口内减去均值并除以标准差（或峰峰值），彻底消除不同模拟放大电路增益与基线高低差异！
2. **极简高准确率网络结构（目标体积 `< 35 KB` Flash，`< 20 KB` Activation RAM）**：
   ```text
   Input (200, 1)
     ─► Conv1D(filters=16, kernel=7, stride=2, ReLU) + BatchNorm   -> (100, 16)
     ─► Conv1D(filters=32, kernel=5, stride=2, ReLU) + BatchNorm   -> (50, 32)
     ─► Depthwise/Conv1D(filters=32, kernel=5, stride=2, ReLU)     -> (25, 32)
     ─► GlobalAveragePooling1D                                     -> (32)
     ─► Dense(5, Softmax)  [类别: 0=N, 1=S, 2=V, 3=F, 4=Q]
   ```
3. **导出 INT8 TFLite 模型**：
   - 使用 TensorFlow Lite Converter 开启全整数量化（提供 200 条 MIT-BIH 代表性校准心拍），导出 `ecg_beat_int8.tflite`（输入/输出可设为 `int8` 或 `float32` 包装）。
   - 同时可升级板载自测波形表（Step 3 `app_dac`），收录一段含真实 **室性早搏（PVC，如 MIT-BIH 记录 106 / 119 / 200）** 的片段用于现场演示。

---

## 3. CubeMX `X-CUBE-AI` 集成与 CMake 构建接入

1. **导入并分析模型**：
   - 在 STM32CubeMX `Software Packs -> Select Components` 中勾选 `STMicroelectronics.X-CUBE-AI`（或新版 `ST Edge AI Core`），导入 `ecg_beat_int8.tflite`；
   - 点击 **Analyze** 确认 Flash 占用 `< 64 KB`（STM32F429 共 1 MB Flash，剩余 >700 KB）、RAM 占用 `< 32 KB`（激活缓冲区也可静态放进外部 SDRAM 或片内 SRAM）；
   - 连接开发板串口跑一次 **Validate on target**，保存 PC 与 MCU 推理误差对比及真实毫秒级推理耗时报告截图（可直接放进结课报告与答辩 PPT）。
2. **CMakeLists.txt 增量挂载**：
   - CubeMX 生成代码后会在工程下产出 `X-CUBE-AI/App/` 源码与 `Middlewares/ST/AI/` 预编译库（如 `NetworkRuntime*_CM4_GCC.a`）；
   - 检查 `cmake/stm32cubemx/CMakeLists.txt` 是否已自动链接该 `.a` 静态库（若未自动加入，在顶层 `CMakeLists.txt` 的 `target_link_libraries` 与 `target_include_directories` 中显式补齐，注意硬件浮点 ABI `-mfloat-abi=hard -mfpu=fpv4-sp-d16` 匹配对应静态库版本）。

---

## 4. `Task_AI` 异步解耦与零协议改动上报（`app_ai.h/.c`）

### 4.1 严禁阻塞实时采样（双任务流水）
- **`Task_ECG`（高优先级）**：在 250 Hz 降采样流上顺带维护一个 256 点小型循环窗；当检出 R 峰后继续收满峰后 120 点（即 R 峰后 `480 ms`）时，将这 200 个 `uint16_t` 样本连同 `hr`、`rr_ms` 塞入深度为 1 的 `q_ai_beat`（用 `xQueueOverwrite` 非阻塞投递，耗时 `< 2 µs`）。
- **`Task_AI`（`osPriorityLow` 低优先级）**：阻塞等待 `q_ai_beat` → 归一化并量化为 `int8` → 记录 `DWT->CYCCNT` 周期计数 → 调用 `ai_ecg_run()` 执行推理 → 计算推理耗时 `infer_ms`（精确到 0.1 ms）与最高类概率 `confidence`。

### 4.2 原生兼容 `PROTOCOL.md`（无需修改后端解析器）
完全复用 [`Web/PROTOCOL.md`](../../Web/PROTOCOL.md) 已有的字段与事件通道：
1. **心律码增强**：当 `Task_AI` 连续或高置信度（`confidence >= 0.80` 且无体动伪影）检出异位搏动 `V (PVC)` 或 `S (PAC)` 时，将端侧心律状态短时标记为 `rhythm_code = 4 (ARRHYTHMIA)`。
2. **结构化事件详情上报**：立即触发一条标准 `EVENT (0x13)`，直接利用协议原生支持的开放 `meta` JSON 对象承载 AI 推理细节：
   ```json
   {
     "event_uid": "boot-a3f19c02-0042",
     "kind": "arrhythmia",
     "severity": "warn",
     "state": "on",
     "orig_tick_ms": 512400,
     "hr": 78,
     "title": "端侧 1D-CNN 识别疑似室性早搏 (PVC)",
     "meta": {
       "ai_model": "1dcnn_int8",
       "ai_class": "V",
       "confidence": 0.96,
       "infer_ms": 4.2,
       "rr_prev_ms": 812,
       "rr_curr_ms": 540
     }
   }
   ```
   - **前端天然展示**：`Web/server` 会自动为该 `arrhythmia` 事件截取前后共 10 s 心电波形并推送到 Web 大屏事件时间线，点开回放即可看到早搏波形与 `meta` 中的模型类别、96% 置信度和 4.2 ms 端侧推理耗时！

---

## 5. 本步验证与交付标准（Definition of Done）

- [ ] 合入 `X-CUBE-AI` 后固件编译通过，开启 `Task_AI` 前后 `Task_ECG` 采样零丢点、LCD 帧率与双网 RTT 无任何劣化。
- [ ] 切换至含 PVC 早搏的 MIT-BIH 自测片段：正常窦性拍分类为 `N` 不乱报，遇到宽大畸形早搏拍准确上报 `EVENT(arrhythmia, ai_class="V")`，单次推理耗时 `< 10 ms`。
