#include "app_lcd.h"
#include "app_data.h"
#include "lcd.h"
#include "lcd_init.h"
#include "delay.h"

/* ------------------ 绘图区参数（屏幕 240x240，屏幕坐标原点在左上角） ------------------ */
/* 坐标系原点放在屏幕左下：横轴 t/s，纵轴 U/V */
#define PLOT_OX       30      /* Y 轴所在的像素列：t = 0 s */
#define PLOT_OY       208     /* X 轴所在的像素行：U = 0 V */
#define PLOT_TOP      10      /* 纵轴顶端像素行：U = 3.3 V */
#define PLOT_X_MAX    226     /* 横轴最右像素列：t = 2.0 s */
#define PLOT_X_STEP   49      /* 横轴刻度间隔 49 px = 0.5 s */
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
    Plot_Label1(2, (uint16_t)(yy - 8),
                (float)(PLOT_OY - yy) * PLOT_V_MAX / (float)(PLOT_OY - PLOT_TOP),
                BLACK);
  }

  /* ---- 轴名 ---- */
  LCD_ShowString(PLOT_OX + 8, 2, (const uint8_t *)"U/V", BLACK, WHITE, 16, 0);
  LCD_ShowString(PLOT_X_MAX - 24, PLOT_OY - 22, (const uint8_t *)"t/s", BLACK, WHITE, 16, 0);
}

/**
  * @brief  把一段循环缓冲里的采样画到坐标系里（滚动显示）
  * @note   每一列取该列内所有采样的最小/最大值，一次开窗画一整段竖线：
  *         既不会漏掉尖峰，也不用每个采样点都重新设置显示窗口。
  *         重画前先把这一列上次画的线段用白色擦掉（记在 s_ymin/s_ymax 里），
  *         这样比 LCD_Fill 整块清屏快，也不会把坐标轴和刻度抹掉。
  */
void App_LCD_DrawWave(const uint16_t *vbuf, uint16_t total,
                      uint16_t start, float t0, uint16_t color)
{
  static int16_t s_ymin[LCD_W];   /* 每列上次画到的 y 范围，0 表示还没画过 */
  static int16_t s_ymax[LCD_W];

  uint16_t px, px0, px1, i, ix0, ix1, k;
  int16_t  y, ymin, ymax;
  float    dt, dpx, a, b;

  if (total == 0) return;

  dt  = 1.0f / ADC_SAMPLE_HZ;                        /* 采样间隔 1 ms */
  dpx = PLOT_T_MAX / (float)(PLOT_X_MAX - PLOT_OX); /* 一个像素列代表的时间 */

  px0 = Plot_X(t0);
  px1 = Plot_X(t0 + (float)total * dt);
  if (px0 <= PLOT_OX) px0 = PLOT_OX + 1;            /* 别覆盖纵轴本身 */

  for (px = px0; px < px1; px++)
  {
    a = (float)(px - PLOT_OX) * dpx - t0;           /* 相对这段数据起点的时间 [a, b) */
    b = a + dpx;
    if (a < 0.0f) a = 0.0f;                         /* 浮点误差别让下标变成负数 */
    if (b < 0.0f) b = 0.0f;
    ix0 = (uint16_t)(a / dt);
    ix1 = (uint16_t)(b / dt);
    if (ix0 > total - 1) ix0 = total - 1;
    if (ix1 > total - 1) ix1 = total - 1;

    ymin = 0x7FFF;
    ymax = -1;
    for (i = ix0; i <= ix1; i++)
    {
      k = (uint16_t)((start + i) % total);          /* 循环缓冲绕回 */
      y = (int16_t)Plot_Y((float)vbuf[k] * PLOT_V_MAX / 4095.0f);
      if (y < ymin) ymin = y;
      if (y > ymax) ymax = y;
    }
    if (ymax < 0) continue;

    /* 擦掉这一列上一次的曲线（s_ymax 为 0 表示该列还没画过；绘图区 y 恒 >= PLOT_TOP） */
    if (s_ymax[px] != 0)
    {
      LCD_Address_Set(px, (uint16_t)s_ymin[px], px, (uint16_t)s_ymax[px]);
      for (y = s_ymin[px]; y <= s_ymax[px]; y++) LCD_WR_DATA(WHITE);
    }

    /* 画这一列的新曲线：整列一次开窗，比逐点 LCD_DrawPoint 快得多 */
    LCD_Address_Set(px, (uint16_t)ymin, px, (uint16_t)ymax);
    for (y = ymin; y <= ymax; y++) LCD_WR_DATA(color);

    s_ymin[px] = ymin;
    s_ymax[px] = ymax;
  }
}
