#!/usr/bin/env python3
"""MIT-BIH 212 格式心电记录 -> wave_out.c 波形表（12 位右对齐 DAC）。

用法：
    python ecg_to_wavetable.py <record.dat> [-o 输出.txt]

默认参数对应 PhysioNet MIT-BIH Arrhythmia Database（360 Hz，增益 200 ADC/mV，
基线 1024，取第 1 通道 MLII）。脚本自动挑选连续 3 拍 R-R 稳定、无期前收缩的
干净片段，窗口首尾都落在 T 波之后的 TP 平段，使波形表循环回绕时接缝自然；
幅度线性归一化到 0.5 ~ 2.8 V（避开 ADC 与 DAC 两端的临界区）。

TIM6 配置按 360 Hz 原生采样率输出（90 MHz / (PSC+1) / (ARR+1) = 360 Hz），
不做重采样，表的点数 = 3 x R-R 折算到 360 Hz。

输出为一段可直接粘进 wave_out.c 的 C 代码（宏 + 数组）。

数据来源示例（开放数据，注明出处即可再分发）：
    https://physionet.org/files/mitdb/1.0.0/100.hea  （MIT-BIH 记录 100）
"""

import argparse
import sys

FS_HZ = 360          # MIT-BIH 采样率
GAIN_ADU_MV = 200.0  # ADC 增成 mV
BASELINE_ADU = 1024  # 零电平

V_MIN, V_MAX = 0.5, 2.8   # 目标电压范围 (V)
DAC_FULL = 4095.0
VREF = 3.3

TIM6_PSC = 249      # 90 MHz / 250 = 360 kHz
TIM6_ARR = 999      # 360 kHz / 1000 = 360 Hz 触发

RR_MIN_S, RR_MAX_S = 0.60, 0.95   # 有效 R-R 范围（36~100 bpm 内取干净段）
RR_JITTER_MS = 40.0               # 3 拍内 R-R 互相差超过此值视为心律不稳/异位搏
START_AFTER_R_S = 0.40            # 窗口起点：R 峰后 0.40 s（T 波后、P 波前的平段）
BEATS = 3


def load_mlii(dat_path):
    """解 212 格式，返回第 1 通道（MLII）全部采样（ADU 原始值）。"""
    with open(dat_path, "rb") as f:
        raw = f.read()
    samples = []
    for i in range(0, len(raw) - 2, 3):
        b0, b1, b2 = raw[i], raw[i + 1], raw[i + 2]
        s1 = b0 | ((b1 & 0x0F) << 8)
        s2 = b2 | ((b1 & 0xF0) << 4)
        samples.append(s1)   # 偶数位 = 通道 1 (MLII)
        samples.append(s2)   # 奇数位 = 通道 2 (V5)，这里不用
    return samples[0::2]


def find_r_peaks(mv, fs):
    """简易 R 峰检测：过 0.8 mV 的局部极大，间距至少 0.3 s。"""
    thr = 0.8
    peaks = []
    last = -10 * fs
    i = 1
    while i < len(mv) - 1:
        if mv[i] > thr and mv[i] >= mv[i - 1] and mv[i] > mv[i + 1] and i - last > 0.3 * fs:
            peaks.append(i)
            last = i
        i += 1
    return peaks


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dat", help="MIT-BIH .dat 文件（212 格式）")
    ap.add_argument("-o", "--out", default=None, help="输出文本文件，缺省打印到 stdout")
    args = ap.parse_args()

    adu = load_mlii(args.dat)
    mv = [(a - BASELINE_ADU) / GAIN_ADU_MV for a in adu]

    peaks = find_r_peaks(mv, FS_HZ)
    if len(peaks) < BEATS + 2:
        sys.exit("R 峰太少，换一段数据")

    # 挑连续 BEATS 拍 R-R 都在正常范围且互相稳定的窗口
    win_start = None
    for k in range(len(peaks) - BEATS):
        rr = [peaks[k + j + 1] - peaks[k + j] for j in range(BEATS)]
        rr_s = [r / FS_HZ for r in rr]
        if not all(RR_MIN_S <= r <= RR_MAX_S for r in rr_s):
            continue
        if (max(rr) - min(rr)) / FS_HZ * 1000 > RR_JITTER_MS:
            continue
        win_start = peaks[k] + round(START_AFTER_R_S * FS_HZ)
        rr_mean = sum(rr) / BEATS
        break
    if win_start is None:
        sys.exit("找不到节律稳定的 3 拍窗口")

    n = BEATS * round(rr_mean)          # 精确按 3 拍点数取整
    seg = mv[win_start:win_start + n]
    if len(seg) != n:
        sys.exit("窗口超出数据长度")

    lo, hi = min(seg), max(seg)
    def to_dac(v):
        volt = V_MIN + (v - lo) * (V_MAX - V_MIN) / (hi - lo)
        dac = round(volt / VREF * DAC_FULL)
        return max(0, min(4095, dac))

    table = [to_dac(v) for v in seg]

    bpm = 60.0 / (rr_mean / FS_HZ)
    lines = []
    lines.append("/* 自动生成：tools/ecg_to_wavetable.py，勿手改数值。")
    lines.append(" * 数据来源：MIT-BIH Arrhythmia Database 记录 100（PhysioNet，")
    lines.append(" * 开放数据 https://physionet.org/content/mitdb/1.0.0/），MLII 导联。")
    lines.append(" * 窗口：R 峰后 %.2f s 起 %d 拍，R-R 约 %.0f ms (%.0f bpm)。" %
                 (START_AFTER_R_S, BEATS, rr_mean / FS_HZ * 1000, bpm))
    lines.append(" * 幅度归一化 %.1f ~ %.1f V（避开两端临界值）。 */" % (V_MIN, V_MAX))
    lines.append("")
    lines.append("#define WAVE_POINTS     %d" % n)
    lines.append("#define WAVE_TIM6_PSC   %d      /* 90 MHz / %d = %d kHz 计数时钟 */"
                 % (TIM6_PSC, TIM6_PSC + 1, 90000 // (TIM6_PSC + 1)))
    lines.append("#define WAVE_TIM6_ARR   %d      /* %d kHz / %d = %d Hz 触发，原生 360 Hz 不重采样 */"
                 % (TIM6_ARR, 90000 // (TIM6_PSC + 1), TIM6_ARR + 1,
                    (90000 // (TIM6_PSC + 1)) * 1000 // (TIM6_ARR + 1)))
    lines.append("")
    lines.append("static uint16_t wave_table[WAVE_POINTS] = {")
    for i in range(0, n, 10):
        chunk = table[i:i + 10]
        lines.append("    " + ",".join("%4d" % v for v in chunk) + "," +
                     ("  /* [%d] */" % i if i % 100 == 0 else ""))
    lines.append("};")

    text = "\n".join(lines) + "\n"
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
        print("写入 %s：%d 点，%.0f bpm，min=%d max=%d DAC" %
              (args.out, n, bpm, min(table), max(table)), file=sys.stderr)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
