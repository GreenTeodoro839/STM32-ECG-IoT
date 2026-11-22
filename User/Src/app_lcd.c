#include "app_lcd.h"
#include "app_data.h"
#include "lcd.h"
#include "lcd_init.h"
#include "delay.h"
#include "spi.h"      /* 滚动重画用 HAL_SPI_Transmit 整块写像素流，绕开逐字节发送 */

/* ------------------ 绘图区参数（屏幕 240x240，屏幕坐标原点在左上角） ------------------ */
/* 坐标系原点放在屏幕左下：滚动模式下横轴表示"距今 t 秒"，0 s 固定在最右，纵轴 U/V */
#define PLOT_OX       54      /* Y 轴所在的像素列；最左 0~25 px 是状态条，放心率 */
#define PLOT_OY       208     /* X 轴所在的像素行：U = 0 V */
#define PLOT_TOP      26      /* 纵轴顶端像素行：U = 3.3 V；顶部 0~25 px 留给轴名，不被曲线刷掉 */
#define PLOT_X_MAX    226     /* 横轴最右像素列：t = 2.0 s */
#define PLOT_X_STEP   43      /* 横轴刻度间隔 43 px = 0.5 s（绘图区宽 226-54 = 172 px） */
#define PLOT_Y_STEP    30     /* 纵轴刻度间隔 30 px = 0.5 V */
#define PLOT_T_MAX    2.0f    /* 横轴时间范围：屏幕上始终是最近 2.0 s */
#define PLOT_V_MAX    3.3f    /* 纵轴电压范围 0 ~ 3.3 V */

/* ------------------ 滚动扫描参数 ------------------ */
#define PLOT_COLS            (PLOT_X_MAX - PLOT_OX)   /* 绘图区总列数 172 */
#define PLOT_FRAME_SAMPLES  12    /* 每积累 12 个采样（12 ms）重画一帧，波形每帧左移约 1 px */

static void Plot_Label1(uint16_t x, uint16_t y, float v, uint16_t fc);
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

  /* ---- 横轴刻度：最右是 0.0（现在），向左每 0.5 s 一格到 2.0 s ---- */
  for (xx = PLOT_OX; xx <= PLOT_X_MAX; xx += PLOT_X_STEP)
  {
    LCD_DrawLine((uint16_t)xx, PLOT_OY - 3, (uint16_t)xx, PLOT_OY + 3, BLACK);
    Plot_Label1((uint16_t)(xx - 12), PLOT_OY + 6,
                (float)(PLOT_X_MAX - xx) * PLOT_T_MAX / (float)(PLOT_X_MAX - PLOT_OX),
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

  /* ---- 轴名：放在绘图区上方的空白条里，滚动重画不会碰到它们 ---- */
  LCD_ShowString(PLOT_OX + 8, 2, (const uint8_t *)"U/V", BLACK, WHITE, 16, 0);
  LCD_ShowString(PLOT_X_MAX - 24, 2, (const uint8_t *)"t/s", BLACK, WHITE, 16, 0);
}

/**
  * @brief  实时滚动显示：整条曲线逐渐向左平移，最新采样固定画在最右一列
  * @param newest_idx  最新已写入的采样下标（来自 App_ADC_NewestIndex()）
  * @note   缓冲正好一圈 2 s = 一整屏，任何时刻屏幕显示的就是整个缓冲：
  *         离现在越近的采样列越靠右，最老的在最左。每积累
  *         PLOT_FRAME_SAMPLES 个采样重画一帧，帧内先算出每一列本帧
  *         曲线的 y 范围（列内实心红线段 + 与左邻列末点的连线，与
  *         旧扫描式画法同款），再逐列与上一帧比较，只重写范围有变化的
  *         列——一次地址窗口内整块 SPI 连写，比逐字节发快一个数量级。
  *         坐标轴、刻度、轴名都在绘图区外，永远不会被刷掉。
  */
void App_LCD_PlotLive(uint16_t newest_idx)
{
  static int16_t  s_ymin[PLOT_COLS];   /* 上一帧该列红色线段的 y 范围 */
  static int16_t  s_ymax[PLOT_COLS];  /* < 0 表示该列还没画过 */
  static int16_t  n_ymin[PLOT_COLS];  /* 本帧算出的各列 y 范围 */
  static int16_t  n_ymax[PLOT_COLS];
  static uint8_t  col_buf[2 * (PLOT_OY - PLOT_TOP + 1)];  /* 单列像素流（RGB565 大端字节序） */
  static uint16_t s_last;              /* 上一帧渲染时对应的缓冲下标 */
  static uint8_t  s_full = 0;          /* 缓冲写满一圈后才开始画，避免上电半窗假数据 */

  const uint16_t total = ADC_DATA_LENGTH;
  uint16_t k, p, px, c, i, n;
  uint32_t age;
  int16_t  y, yy, lo, hi, ulo, uhi;
  int16_t  cur_lo = 0, cur_hi = -1, prev_y = 0;
  uint16_t cur_c = 0xFFFF;   /* 正在累计的列下标，先置无效 */
  uint8_t  have_prev = 0;

  /* ---- 缓冲还没写满一圈：等它转完再动笔，第一帧就是完整的 2 s 波形 ---- */
  if (!s_full)
  {
    if (newest_idx < s_last)          /* 下标回绕了，说明整圈已经写满 */
    {
      s_full = 1;
      for (i = 0; i < PLOT_COLS; i++) s_ymax[i] = -1;
    }
    else { s_last = newest_idx; return; }
  }

  /* ---- 攒够一帧的采样再重画（主循环空转时这里立即返回） ---- */
  if ((uint16_t)(newest_idx + total - s_last) % total < PLOT_FRAME_SAMPLES)
    return;

  /* ---- 第一遍：从最老到最新扫一遍缓冲，算出每一列本帧的 y 范围 ---- */
  for (i = 0; i < PLOT_COLS; i++) n_ymax[i] = -1;

  age = total - 1;                     /* 该采样离"现在"隔着多少个采样 */
  for (k = 0; k < total; k++)
  {
    p  = (uint16_t)((newest_idx + 1 + k) % total);   /* k=0 是最老的一个 */
    y  = (int16_t)Plot_Y((float)g_adc1_data[p] * PLOT_V_MAX / 4095.0f);
    px = (uint16_t)(PLOT_X_MAX - age * (uint32_t)(PLOT_X_MAX - PLOT_OX) / (total - 1));
    if (px <= PLOT_OX) px = PLOT_OX + 1;             /* 别覆盖纵轴本身 */
    c  = px - (PLOT_OX + 1);

    if (c != cur_c)   /* 进入新的一列：收尾上一列；与左邻末点的连线记在新列 */
    {
      if (cur_c != 0xFFFF) { n_ymin[cur_c] = cur_lo; n_ymax[cur_c] = cur_hi; }
      cur_c = c;
      if (have_prev)
      {
        cur_lo = (prev_y < y) ? prev_y : y;
        cur_hi = (prev_y < y) ? y : prev_y;
      }
      else { cur_lo = cur_hi = y; }
    }
    if (y < cur_lo) cur_lo = y;       /* 同一列的后续采样并入范围 */
    if (y > cur_hi) cur_hi = y;

    prev_y   = y;
    have_prev = 1;
    age--;
  }
  n_ymin[cur_c] = cur_lo;
  n_ymax[cur_c] = cur_hi;

  /* ---- 第二遍：逐列对比新旧范围，只重写有变化的部分 ---- */
  for (i = 0; i < PLOT_COLS; i++)
  {
    lo = n_ymin[i];
    hi = n_ymax[i];
    if (hi < 0) continue;                              /* 本帧没有样本落进这列（保险） */
    if (s_ymax[i] == hi && s_ymin[i] == lo) continue;   /* 范围没变：整列不用动 */

    px = PLOT_OX + 1 + i;
    if (s_ymax[i] < 0)                                 /* 该列第一次画：只写新线段 */
    {
      ulo = lo;
      uhi = hi;
    }
    else                                               /* 老范围里露出来的地方补白，新范围写红 */
    {
      ulo = (s_ymin[i] < lo) ? s_ymin[i] : lo;
      uhi = (s_ymax[i] > hi) ? s_ymax[i] : hi;
    }

    n = 0;
    for (yy = ulo; yy <= uhi; yy++)
    {
      uint16_t col = (yy >= lo && yy <= hi) ? RED : WHITE;
      col_buf[n++] = (uint8_t)(col >> 8);
      col_buf[n++] = (uint8_t)(col & 0xFF);
    }
    LCD_Address_Set(px, (uint16_t)ulo, px, (uint16_t)uhi);
    HAL_SPI_Transmit(&hspi5, col_buf, n, 20);          /* 整块连写，绕开逐字节 HAL 开销 */

    s_ymin[i] = lo;
    s_ymax[i] = hi;
  }

  s_last = newest_idx;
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
