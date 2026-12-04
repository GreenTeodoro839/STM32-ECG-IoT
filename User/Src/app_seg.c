#include "app_seg.h"
#include "ch455.h"    /* 官方例程库（User/CH455）：CH455_Display、CH450_buf_index */

/* 数码管显示心率：第一位(最左)保持灭，后三位显示 bpm。
 * 与 LCD 状态条同语义：0=未测得显示"--"；前导零熄灭（74 -> " 7 4"）。
 * 数码管位号 1~4 对应 CH450 缓冲索引 2~5；写 0 即该位熄灭。 */
void App_Seg_ShowHR(uint16_t bpm)
{
  if (bpm == 0)                       /* 未测得：右侧两位摆 "--" */
  {
    CH450_buf_index(3, 0);            /* 第 2 位灭 */
    CH450_buf_index(4, 0x40);         /* 段 g = 横杠 */
    CH450_buf_index(5, 0x40);
    return;
  }
  if (bpm > 999) bpm = 999;
  {
    uint8_t h = (uint8_t)((bpm / 100) % 10);
    uint8_t t = (uint8_t)((bpm / 10) % 10);
    uint8_t u = (uint8_t)(bpm % 10);

    if (h) CH455_Display(2, h); else CH450_buf_index(3, 0);   /* 百位 */
    if (h || t) CH455_Display(3, t); else CH450_buf_index(4, 0); /* 十位 */
    CH455_Display(4, u);                                        /* 个位 */
  }
}
