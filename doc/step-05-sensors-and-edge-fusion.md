# Step 5：板载四传感器驱动与临床防误报融合（`Task_Sensor` 总线看门人）

> **前置条件**：Step 1 ~ Step 3（`I2C2` 初始化、RTOS 任务与事件/遥测上报接口就绪）。  
> **本步目标**：将开发板焊好的 4 颗环境与姿态传感器（`MPU6050`、`BMP280`、`AP3216C`、`AHT10`）全部揉进心电监护的临床逻辑中。严格遵守 `PROTOCOL.md` 铁律：**严禁上传寄存器 Raw Data**，全部在 STM32 本地校准解算后按 1 Hz 上报 `TELEMETRY (0x12)` 并在边沿触发 `EVENT (0x13)`。

---

## 1. 总线拓扑与三大硬件暗坑规避

### 1.1 双总线隔离与 `Task_Sensor` 独占访问
- **硬件 `I2C2`（`PH4` SCL / `PH5` SDA，100 kHz）**：并联挂载 `24LC02 (0x50)`、`MPU6050 (0x68)`、`BMP280 (0x76)`、`AP3216C (0x1E)`（以及本计划不启用的 `AK09915 0x0D`）。
- **独立软 I2C（`PF10` / `PH15`，~100 kHz）**：独占连接 `AHT10 (0x38)`。
- **并发红线**：**只有 `Task_Sensor` 有权调用 `I2C2` 和 `AHT10` 驱动函数**！
  - `PA3 (AP3216_INT)` 或 `PI9 (MPU6050_INT)` 外部中断触发时，ISR 里只调用 `xTaskNotifyFromISR()` 置位事件比特（抢占优先级设为 `6`），绝不在中断里读寄存器；
  - 其他任务修改配置需写 `24LC02` 时，通过队列投递给 `Task_Sensor` 串行代写；
  - 所有 `HAL_I2C_Mem_Read/Write` 统一带超时（`20 ms`），若偶发 `HAL_BUSY` / `HAL_TIMEOUT`，自动调用总线恢复函数（重置 `I2C2` 外设 + 9 个 SCL 脉冲）隔离单器件故障，绝不卡死整个系统。

### 1.2 必避硬件暗坑清单（已核对原理图与教材实测源码）
1. **`AP3216C` 从机地址丝印错误**：原理图丝印写的是 `ADDERS 0011111 (0x1F)`，芯片真实 7 位从机地址为 **`0x1E`**（HAL 库传 `0x1E << 1 = 0x3C`）。
2. **`AHT10` 原理图网络标号反标**：原理图把 `AHT10` 2 脚 `SDA` 连到了网络 `AHT10_SCL (PF10)`，3 脚 `SCL` 连到了网络 `AHT10_SDA (PH15)`。以开发板教材第 104 页实测通过的驱动为准：**`PF10` 配置为双向 `SDA`（切换输入/输出模式），`PH15` 配置为推挽输出 `SCL`**。
3. **`AK09915` 静默处理**：虽然不读磁力计，但它在同一条 `I2C2` 总线上；保持其默认掉电态即可（无需拉动 `PI11`），上电扫描 `I2C2` 看到 `0x0D / 0x1E / 0x50 / 0x68 / 0x76` 应答即证明整条总线健康。

---

## 2. 四颗传感器的采样节拍与端侧解算逻辑

`Task_Sensor` 采用 **20 ms（50 Hz）主节拍** 驱动分频状态机，每满 1 s（50 拍）汇总打包一帧 `TELEMETRY (0x12)`：

### 2.1 `MPU6050`（50 Hz 采样，`I2C2` `0x68`）—— 体动伪影抑制、姿态与三阶段跌倒检测
- **量程配置**：加速度计 `±8g`（防跌倒撞击削顶，灵敏度 `4096 LSB/g`），陀螺仪 `±500 dps`，片内 DLPF 设为 `20 Hz`。上电静置 1 s 采集均值作为基准重力方向矢量（支持任意安装朝向自动求相对倾角！）。
- **解算指标（严格对应 `TELEMETRY` 字段）**：
  1. 合加速度模长 $a_{\text{mag}} = \sqrt{a_x^2 + a_y^2 + a_z^2}$（单位 `g`，静息约 `1.00 g`），按 25 Hz（每 2 拍取 1 点）存入长度 `100`（4 秒窗口）的环形数组 `acc_mag_ring[100]`。
  2. **倾角 `tilt_deg`（`0 ~ 180` 度）**：当前重力低通滤波矢量与直立/基准矢量的夹角。
  3. **体动评分 `motion_score`（`0 ~ 100`）**：基于最近 1 s 合加速度方差 $\sigma_a^2$ 线性映射；当 `motion_score >= 35` 时，置位全局原子标志 **`ECG_FLAG_MOTION (0x10)`**，通知 `Task_ECG` 抑制心率过速/过缓误报并在 Web 波形底色标出体动伪影带。
  4. **计步 `steps` 与姿态 `posture`**：
     - 峰值过阈值（`~1.25 g`）+ 步频窗（`0.3 ~ 2.0 s`）累加 `steps`；
     - 结合 `tilt_deg` 与 `motion_score` 输出枚举：`"fallen"`（跌倒锁定中） / `"walking"`（近 3 s 有连续步数） / `"supine"`（平卧，`tilt_deg > 65°` 且安静） / `"sitting"` 或 `"standing"`。
- **三阶段跌倒状态机（联动 `fall_sens`: `low/medium/high` 阈值）**：
  - `IDLE` → **阶段 1（冲击/失重触发）**：检测到瞬时合加速度峰值 `impact_g > thr_impact`（如 `low=3.2g, medium=2.6g, high=2.1g`，可选前置 `<0.6g` 失重谷）；记录冲击前 1 s 倾角 `tilt_before_deg`。
  - **阶段 2（冲击后姿态确认，0.5 ~ 1.5 s）**：等待剧烈翻滚平息。
  - **阶段 3（静止卧倒确认，1.5 ~ 3.5 s）**：冲击后连续静止（方差低于静息阈值）满 `still_sec >= 2.0 s` 且姿态发生大角度改变（`|tilt_after_deg - tilt_before_deg| >= 45°` 或 `tilt_after_deg >= 60°`，同时可结合下方 `BMP280` 高度下降加权置信度 `confidence`）→ **确认跌倒**！
  - 触发动作：置 `posture = "fallen"`，启动本地高级声光 + GTTS 告警，并立即上报 `EVENT(kind="fall", severity="critical")`，在 `meta` 中完整填入 `impact_g`、`tilt_before_deg`、`tilt_after_deg`、`still_sec`、`confidence`、`acc_fs: 25` 及最近 4 秒（或精简抽样）的 `acc_mag_g` 包络数组！

### 2.2 `BMP280`（2 Hz 采样，`I2C2` `0x76`）—— 气压趋势与高度辅助判别
- 初始化校验 `CHIPID == 0x58`，读出 `0x88..0xA1` 出厂校准系数，配置为 Normal Mode + 16× 气压过采样 + 16 阶内部 IIR 滤波。
- 8 点滑动平均输出 `press_hpa`（精确到 0.1 hPa）。
- **端侧气压趋势环（1 小时滑窗）**：每分钟记录 1 个均值点（共 60 点，仅占 240 Bytes RAM），比较当前气压与 1 小时前（开机不足 1 小时则与最早记录点按比例推算）差值 $\Delta P$：
  - $|\Delta P| < 1.5\text{ hPa}$ → `"stable"`；$\Delta P \ge 1.5\text{ hPa}$ → `"rising"`；$\Delta P \le -1.5\text{ hPa}$ → `"falling"`；
  - 若 $\Delta P \le -3.0\text{ hPa}$，触发边沿 `EVENT(kind="env_pressure", meta={"press_hpa":..., "delta_1h_hpa":...})`（低气压诱发心血管不适预警）。
- **跌倒防误报加分联动**：比较冲击前 1 s 与冲击后 2 s 的短时气压差（地面比桌面/站立高约 `0.5 ~ 1.2 m`，对应气压上升约 `+6 ~ +14 Pa`）；若“拍桌子”只有冲击没有倾角变化与气压抬升，直接压低 `confidence` 过滤假跌倒！

### 2.3 `AHT10`（0.5 Hz 非阻塞两步采样，`PF10/PH15`）—— 温湿度与热应激评估
- **非阻塞读法**：第 $k$ 秒发 `0xAC 0x33 0x00` 触发测量后立即让出 CPU（**绝不 `delay_ms(80)` 死等**），100 ms 后的下一拍再读 6 字节转换出 `temp_c` 与 `humi_pct`。
- **体感热指数 `heat_index_c` 与环境分级 `env_level`**：
  - 采用 Rothfusz / Steadman 简化公式由 `temp_c` 和 `humi_pct` 计算 `heat_index_c`；
  - 对照 `app_cfg` 下发的动态阈值（`temp_high`, `temp_low`, `humi_high`）：
    - 正常区间 → `"comfort"`；
    - 温度超限或 `heat_index_c >= 32.0` 或湿度超 `humi_high` → `"warn"`（严重超限如 `temp_c >= temp_high + 4` 或 `heat_index_c >= 38` 升为 `"danger"`）；
    - 超限边沿自动上报 `EVENT(kind="env_temp")` 或 `EVENT(kind="env_humi")`（带滞回区间 `±0.5 ℃ / ±3%` 防边界抖动刷屏）。

### 2.4 `AP3216C`（5 Hz 轮询 + `PA3` 中断，`I2C2` `0x1E`）—— 环境光自适应与隔空挥手静音
- 初始化写系统配置寄存器 `0x00 = 0x03`（ALS + PS 同时开启），配置 PS 高阈值触发 `PA3` 下降沿中断（或 5 Hz 直接读 PS 寄存器，加防误触确认）。
- **ALS 环境光**：换算环境照度 `lux`，映射 `light_state`：
  - `lux < 15` → `"night"`（自动通过 `CH455` 指令将数码管占空比降至 `2/8` 柔和护眼模式）；
  - `15 <= lux < 120` → `"dim"`；`lux >= 120` → `"day"`（恢复数码管正常亮度）。
- **PS 无接触挥手消音（医院防交叉感染亮点）**：
  - 当检测到手掌靠近（`PS_Data > thr_near` 且 `IR_overflow == 0`）并在 `150 ~ 1200 ms` 内移开（完整一次“挥手掠过”动作，避免遮挡常触发）：
  - 立即调用本地静音 `60 s`（若处于跌倒预报警或常规超限告警均消音），并上报 `EVENT(kind="local_mute", state="on", meta={"source": "ap3216c_wave"})`！

---

## 3. 本步验证与交付标准（Definition of Done）

- [ ] 上电 `I2C2` 扫描自检通过，Web 大屏单床详情页每秒刷新温湿度、气压、照度、姿态、步数与 SDRAM 水位，所有 JSON 字段名与枚举 100% 匹配 `PROTOCOL.md` 第 4.4 节（后端零 `ProtocolError`）。
- [ ] **体动防误报验证**：手持开发板剧烈晃动使心电信号畸变，Web 端出现体动伪影标志（`motion_score` 升高、`ecg_flags` `bit4=1`），期间不误触发心动过速告警。
- [ ] **跌倒检测验证**：模拟开发板跌落到软垫并平躺静止 2 秒，触发 `fall` 红色紧急事件，Web 端回放弹窗能同时看到 10 s 心电快照与 `acc_mag_g` 冲击包络。
- [ ] **隔空挥手静音验证**：制造心率超限使蜂鸣器报警，手掌在 `AP3216C` 上方挥过，蜂鸣器立即静音且 Web 事件流出现 `local_mute (ap3216c_wave)`。
