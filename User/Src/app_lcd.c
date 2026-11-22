#include "app_lcd.h"
#include "app_data.h"
#include "lcd.h"
#include "lcd_init.h"
#include "delay.h"

/* ------------------ 绘图区参数（屏幕 240x240，屏幕坐标原点在左上角） ------------------ */
/* 坐标系原点放在屏幕左下：横轴 t/s，纵轴 U/V */
#define PLOT_OX       54      /* Y 轴所在的像素列：t = 0 s；最左 0~25 px 是状态条，放心率 */
#define PLOT_OY       208     /* X 轴所在的像素行：U = 0 V */
#define PLOT_TOP      10      /* 纵轴顶端像素行：U = 3.3 V */
#define PLOT_X_MAX    226     /* 横轴最右像素列：t = 2.0 s */
#define PLOT_X_STEP   43      /* 横轴刻度间隔 43 px = 0.5 s（绘图区宽 226-54 = 172 px） */
#define PLOT_Y_STEP    30     /* 纵轴刻度间隔 30 px = 0.5 V */
#define PLOT_T_MAX    2.0f    /* 横轴时间范围 0 ~ 2.0 s */
#define PLOT_V_MAX    3.3f    /* 纵轴电压范围 0 ~ 3.3 V */

static void Plot_Label1(uint16_t x, uint16_t y, float v, uint16_t fc);
static uint16_t Plot_X(float t);
static uint16_t Plot_Y(float v);

/**
  * @brief  用 8x16 点阵显示一位整数 + 一位小数（如 "0.5"），只用于 0 ~ 9.9 的非负值
  * @note   坐标轴刻度值固定一位小数更整齐，避免 LCD_ShowFloatNum1 的精度坑
  */
static void Plot_Label1(uint16_t x, uint16_t y, float v, uint16_t fc)
{
  uint8_t s[4];
  int16_t n = (int16_t)(v * 10.0f + 0.5f);      /* 0.5 -> 5, 3.3 -> 33 */

  s[0] = (uint8_t)('0' + (n / 10) % 10);
  s[1] = '.';
  s[2] = (uint8_t)('0' + n % 10);
  s[3] = 0;
  LCD_ShowString(x, y, s, fc, WHITE, 16, 0);    /* mode=0：连同白色背景一起写，不留残影 */
}

/**
  * @brief  时间（秒）-> 屏幕像素列
  * @note   超出绘图区的值会被钳位，避免把负坐标传进 uint16_t 参数
  */
static uint16_t Plot_X(float t)
{
  float px = (float)PLOT_OX + t * (float)(PLOT_X_MAX - PLOT_OX) / PLOT_T_MAX;

  if (px < (float)PLOT_OX)    px = (float)PLOT_OX;
  if (px > (float)PLOT_X_MAX) px = (float)PLOT_X_MAX;
  return (uint16_t)(px + 0.5f);
}

/**
  * @brief  电压（伏）-> 屏幕像素行
  * @note   屏幕 y 向下增大，所以要做翻转
  */
static uint16_t Plot_Y(float v)
{
  float py = (float)PLOT_OY - v * (float)(PLOT_OY - PLOT_TOP) / PLOT_V_MAX;

  if (py > (float)PLOT_OY)  py = (float)PLOT_OY;
  if (py < (float)PLOT_TOP) py = (float)PLOT_TOP;
  return (uint16_t)(py + 0.5f);
}

void App_LCD_Init(void)
{
  delay_init(180);
  LCD_Init();
  LCD_Fill(0, 0, LCD_W, LCD_H, WHITE);
}

/**
  * @brief  画坐标轴：横轴 t + 箭头，纵轴 U + 箭头，刻度是短竖线/短横线
  */
void App_LCD_DrawAxes(void)
{
  int16_t xx, yy;

  /* ---- 横轴 t + 箭头 ---- */
  LCD_DrawLine(PLOT_OX, PLOT_OY, LCD_W - 4, PLOT_OY, BLACK);
  LCD_DrawLine(LCD_W - 4, PLOT_OY, LCD_W - 10, PLOT_OY - 4, BLACK);
  LCD_DrawLine(LCD_W - 4, PLOT_OY, LCD_W - 10, PLOT_OY + 4, BLACK);

  /* ---- 纵轴 U + 箭头 ---- */
  LCD_DrawLine(PLOT_OX, PLOT_OY, PLOT_OX, 4, BLACK);
  LCD_DrawLine(PLOT_OX, 4, PLOT_OX - 4, 10, BLACK);
  LCD_DrawLine(PLOT_OX, 4, PLOT_OX + 4, 10, BLACK);

  /* ---- 横轴刻度：0.0 ~ 2.0 s，每 0.5 s 一格 ---- */
  for (xx = PLOT_OX; xx <= PLOT_X_MAX; xx += PLOT_X_STEP)
  {
    LCD_DrawLine((uint16_t)xx, PLOT_OY - 3, (uint16_t)xx, PLOT_OY + 3, BLACK);
    Plot_Label1((uint16_t)(xx - 12), PLOT_OY + 6,
                (float)(xx - PLOT_OX) * PLOT_T_MAX / (float)(PLOT_X_MAX - PLOT_OX),
                BLACK);
  }

  /* ---- 纵轴刻度：0.0 ~ 3.0 V，每 0.5 V 一格 ---- */
  for (yy = PLOT_OY; yy >= PLOT_TOP; yy -= PLOT_Y_STEP)
  {
    LCD_DrawLine(PLOT_OX - 3, (uint16_t)yy, PLOT_OX + 3, (uint16_t)yy, BLACK);
    Plot_Label1(26, (uint16_t)(yy - 8),   /* 刻度数字右移，别侵入左侧状态条 */
                (float)(PLOT_OY - yy) * PLOT_V_MAX / (float)(PLOT_OY - PLOT_TOP),
                BLACK);
  }

  /* ---- 轴名 ---- */
  LCD_ShowString(PLOT_OX + 8, 2, (const uint8_t *)"U/V", BLACK, WHITE, 16, 0);
  LCD_ShowString(PLOT_X_MAX - 24, PLOT_OY - 22, (const uint8_t *)"t/s", BLACK, WHITE, 16, 0);
}

/**
  * @brief  实时画笔：把 newest_idx 之前还没画的采样逐个画上去（示波器扫描式）
  * @note   缓冲正好一圈 2 s = 一整屏，采样下标直接就是横轴位置：
  *         笔尖从最左扫到最右，回到最左开始新的一轮。
  *         笔进入新的一列时，先把上一轮扫描留在该列的旧曲线段擦掉
  *         （记在 s_ymin/s_ymax 里，s_stamp 记它是哪一轮画的），
  *         比整窗重画便宜得多，也不会把坐标轴和刻度抹掉。
  *         每个采样和上一个点连线，笔到头换轮时不跨轮连线。
  */
void App_LCD_PlotLive(uint16_t newest_idx)
{
  static int16_t  s_ymin[LCD_W];    /* 该列本轮扫描画到的 y 范围 */
  static int16_t  s_ymax[LCD_W];
  static uint8_t  s_stamp[LCD_W];   /* 该列最近一次被画是哪一轮扫描 */
  static uint16_t s_next;           /* 下一个要画的采样下标 */
  static uint16_t s_sweep = 1;      /* 扫描轮次号 */
  static int16_t  s_prev_y;         /* 上一个采样点的 y，用于连线 */
  static uint8_t  s_have_prev = 0;

  const uint16_t total = ADC_DATA_LENGTH;
  const float    dt    = 1.0f / ADC_SAMPLE_HZ;   /* 采样间隔 1 ms */
  /* y 只保存当前采样的像素行；擦除/绘制循环用专职计数器 k。
   * 千万别拿 y 当循环计数器：循环退出时 k 停在越界值上，
   * 若复用 y 会把 ymax+1 写进 s_prev_y，s_ymax 随之每个采样 +1
   * 永续上涨（越界窗口在屏上回卷，就是曾经"乱画"的根因）。 */
  int16_t  y, y0, ymin, ymax, k;
  uint16_t px;

  while (s_next != newest_idx)
  {
    /* ---- 采样 -> 像素 ---- */
    y  = (int16_t)Plot_Y((float)g_adc1_data[s_next] * PLOT_V_MAX / 4095.0f);
    px = Plot_X((float)s_next * dt);
    if (px <= PLOT_OX) px = PLOT_OX + 1;         /* 别覆盖纵轴本身 */

    /* ---- 进入新的一列：擦掉上一轮留在这里的旧曲线 ---- */
    if (s_stamp[px] != (uint8_t)s_sweep)
    {
      if (s_ymax[px] > 0)   /* 0 表示该列从没画过（绘图区 y 恒 >= PLOT_TOP） */
      {
        LCD_Address_Set(px, (uint16_t)s_ymin[px], px, (uint16_t)s_ymax[px]);
        for (k = s_ymin[px]; k <= s_ymax[px]; k++) LCD_WR_DATA(WHITE);
      }
      s_stamp[px] = (uint8_t)s_sweep;
      s_ymin[px]  = 0x7FFF;
      s_ymax[px]  = -1;
    }

    /* ---- 和上一个采样点连线（换轮后第一个点不连） ---- */
    y0   = s_have_prev ? s_prev_y : y;
    ymin = (y0 < y) ? y0 : y;
    ymax = (y0 < y) ? y   : y0;

    LCD_Address_Set(px, (uint16_t)ymin, px, (uint16_t)ymax);
    for (k = ymin; k <= ymax; k++) LCD_WR_DATA(RED);

    /* 记下本轮该列画过的范围，供下一轮擦除 */
    if (ymin < s_ymin[px]) s_ymin[px] = ymin;
    if (ymax > s_ymax[px]) s_ymax[px] = ymax;

    s_prev_y    = y;
    s_have_prev = 1;
    s_next++;
    if (s_next >= total)          /* 一屏扫完：笔回到最左，开始新一轮 */
    {
      s_next = 0;
      s_sweep++;
      s_have_prev = 0;
    }
  }
}

/**
  * @brief  在左侧状态条显示心率："HR" + 红色读数 + "bpm"
  * @param  bpm  30~200；0 = 尚未测得，显示 "--"
  * @note   8x16 字体三个字符宽 24 px，正好放进 0~25 px 状态条；
  *         mode=0 连白底一起写，前导空格负责擦掉旧数字，不留残影；
  *         只在数值变化时调用，不会反复刷屏
  */
void App_LCD_ShowHR(uint16_t bpm)
{
  uint8_t s[4];

  LCD_ShowString(0, 8,  (const uint8_t *)"HR",  BLACK, WHITE, 16, 0);
  LCD_ShowString(0, 44, (const uint8_t *)"bpm", BLACK, WHITE, 16, 0);

  if (bpm == 0)
  {
    LCD_ShowString(0, 26, (const uint8_t *)" --", RED, WHITE, 16, 0);
    return;
  }
  if (bpm > 999) bpm = 999;

  s[0] = (bpm >= 100) ? (uint8_t)('0' + bpm / 100)     : ' ';
  s[1] = (bpm >= 10)  ? (uint8_t)('0' + bpm / 10 % 10) : ' ';
  s[2] = (uint8_t)('0' + bpm % 10);
  s[3] = 0;
  LCD_ShowString(0, 26, s, RED, WHITE, 16, 0);
}
