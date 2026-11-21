#include "app_hr.h"
#include "app_data.h"

/* ------------------ 心率检测参数（采样 1 kHz，1 个采样 = 1 ms） ------------------ */
/* 简化 Pan-Tompkins，增量式逐采样处理，只靠几个静态状态，不占大缓冲：
 *   1. 指数基线跟踪：去掉电极直流偏置和呼吸引起的基线漂移；
 *   2. 一阶微分再平方：R 波斜率陡，微分后能量集中；平缓的 T/P 波被平方
 *      强烈压低（斜率差 10 倍，能量差 100 倍），天然抗 T 波误触发；
 *   3. 80 ms 滑动求和把 R 波聚成一个包络尖峰；
 *   4. 自适应阈值 + 不应期从包络里挑 R 波，R-R 间期折算心率。
 */
#define HR_BASE_ALPHA   0.0015f  /* 基线跟踪系数：时间常数约 0.67 s */
#define HR_MWI_LEN      80       /* 包络滑动窗 80 点 = 80 ms */
#define HR_SIG_DECAY    0.0008f  /* 无拍时信号水平回落系数（约 1.2 s） */
#define HR_NOISE_UP     0.001f   /* 噪声水平抬升系数（慢，免得被毛刺抬着走） */
#define HR_NOISE_DOWN   0.15f    /* 噪声水平回落系数（快，安静段立即跟随） */
#define HR_TH_FRAC      0.30f    /* 检测阈值 = 噪声 + 0.30*(信号-噪声) */
#define HR_CAND_MS      200      /* 候选 R 波最多跟踪 200 ms */
#define HR_REFRACT_MS   250      /* 不应期：两拍至少隔 250 ms（上限 240 bpm） */
#define HR_RR_MIN_MS    300      /* 有效 R-R 范围 300~2000 ms，对应 30~200 bpm */
#define HR_RR_MAX_MS    2000
#define HR_RR_N         4        /* 平均最近 4 个 R-R，压掉单拍抖动 */

static uint16_t s_next;            /* 下一个要处理的采样下标 */
static uint32_t s_ms;              /* 已处理采样数 = 时间轴 ms */
static uint8_t  s_first = 1;       /* 用第一个采样初始化基线，避免上电暂态 */
static float    s_base;            /* 直流基线估计 */
static float    s_dprev;           /* 去直流后的上一个采样值 */
static float    s_sq[HR_MWI_LEN];  /* 微分平方滑动窗 */
static uint16_t s_sq_pos;
static float    s_sq_sum;          /* 窗内和 = 检测包络 */
static float    s_noise;           /* 包络噪声水平 */
static float    s_sig;             /* 包络 QRS 峰水平 */
static uint8_t  s_in_cand;         /* 正在跟踪一个候选 R 波 */
static float    s_cand_max;        /* 候选期间的包络最大值 */
static uint32_t s_cand_ms;         /* 候选起点 = 本拍 R 波时刻 */
static uint32_t s_last_ms;         /* 上一拍时刻 */
static uint8_t  s_need_anchor = 1; /* 上电/复位后第一拍只做锚点，不计 R-R */
static uint16_t s_rr[HR_RR_N];     /* 最近几个有效 R-R 间期 */
static uint8_t  s_rr_pos;
static uint8_t  s_rr_cnt;
static uint16_t s_bpm;             /* 心率结果，0 = 尚无有效值 */

/**
  * @brief  确认一个 R 波：更新锚点，把 R-R 间期折进平均心率
  */
static void HR_Beat(uint32_t beat_ms)
{
  uint32_t rr = beat_ms - s_last_ms;
  uint32_t sum = 0;
  uint8_t  i;

  s_last_ms = beat_ms;

  if (rr > HR_RR_MAX_MS)           /* 信号断开超过 2 s：历史作废，本拍重新当锚点 */
  {
    s_rr_cnt = 0;
    s_bpm    = 0;
    return;
  }
  if (s_need_anchor)               /* 上电/复位后的第一拍没有可信的 R-R */
  {
    s_need_anchor = 0;
    return;
  }
  if (rr < HR_RR_MIN_MS)           /* 隔得太近的多半是噪声重复触发：丢弃 */
    return;

  s_rr[s_rr_pos] = (uint16_t)rr;
  s_rr_pos = (uint8_t)((s_rr_pos + 1) % HR_RR_N);
  if (s_rr_cnt < HR_RR_N) s_rr_cnt++;

  for (i = 0; i < s_rr_cnt; i++) sum += s_rr[i];
  s_bpm = (uint16_t)(60000u / (sum / s_rr_cnt));
}

/**
  * @brief  增量处理新采样：追平 newest_idx，检测 R 波并更新心率
  * @param  newest_idx  最新已写入的采样下标（来自 App_ADC_NewestIndex()）
  * @note   和实时画笔一样在主循环里反复调用，笔迹和检测各自独立计进度
  */
void App_HR_Task(uint16_t newest_idx)
{
  float x, d, e, env, th;

  while (s_next != newest_idx)
  {
    x = (float)g_adc1_data[s_next];
    s_ms++;

    if (s_first)                   /* 第一个采样：免得基线从 0 爬升出假峰 */
    {
      s_first = 0;
      s_base  = x;
    }

    /* ---- 去直流，微分平方，80 ms 窗滑动求和成包络 ---- */
    s_base += (x - s_base) * HR_BASE_ALPHA;
    d = x - s_base;
    e = (d - s_dprev) * (d - s_dprev);
    s_dprev = d;
    s_sq_sum += e - s_sq[s_sq_pos];
    s_sq[s_sq_pos] = e;
    s_sq_pos = (uint16_t)((s_sq_pos + 1) % HR_MWI_LEN);
    env = s_sq_sum;

    if (s_ms == HR_MWI_LEN)         /* 窗刚填满：用当前包络初始化噪声/信号水平 */
    {
      s_noise = env;
      s_sig   = env;
    }

    /* ---- 噪声水平：安静段快速回落，抬升要慢 ---- */
    if (env < s_noise) s_noise += (env - s_noise) * HR_NOISE_DOWN;
    else               s_noise += (env - s_noise) * HR_NOISE_UP;

    /* ---- 信号水平：峰保持（跟随包络新高），无拍时缓慢回落 ---- */
    if (env > s_sig) s_sig = env;
    else             s_sig += (s_noise - s_sig) * HR_SIG_DECAY;

    th = s_noise + (s_sig - s_noise) * HR_TH_FRAC;

    /* ---- 候选 R 波：过阈值进入，包络回落或超时结束 ---- */
    if (s_in_cand)
    {
      if (env > s_cand_max) s_cand_max = env;
      if (env < s_cand_max * 0.5f || s_ms - s_cand_ms >= HR_CAND_MS)
      {
        /* 峰值不足噪声 3 倍的候选当毛刺丢弃 */
        if (s_cand_max > 3.0f * s_noise)
        {
          HR_Beat(s_cand_ms);
          if (s_cand_max > s_sig) s_sig = s_cand_max;
        }
        s_in_cand = 0;
      }
    }
    else if (env >= th && s_ms - s_last_ms >= HR_REFRACT_MS)
    {
      s_in_cand  = 1;
      s_cand_ms  = s_ms;
      s_cand_max = env;
    }

    s_next++;
    if (s_next >= ADC_DATA_LENGTH) s_next = 0;
  }
}

/**
  * @brief  查询最近一次测得的心率
  * @retval 30~200 bpm；0 = 尚未测得有效值
  */
uint16_t App_HR_GetBPM(void)
{
  return s_bpm;
}
