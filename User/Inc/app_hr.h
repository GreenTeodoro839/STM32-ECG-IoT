#ifndef __APP_HR_H
#define __APP_HR_H

#include <stdint.h>

/**
  * @brief  增量处理新采样：ECG 的 R 波检测与心率计算
  * @param  newest_idx  最新已写入的采样下标（来自 App_ADC_NewestIndex()）
  * @note   主循环里和 App_LCD_PlotLive 一样反复调用即可，
  *         内部自己记住处理进度，自动追上 DMA 的写入位置
  */
void App_HR_Task(uint16_t newest_idx);

/**
  * @brief  查询最近一次测得的心率
  * @retval 30~200 bpm；0 表示尚未测得有效值（屏上显示 "--"）
  */
uint16_t App_HR_GetBPM(void);

#endif /* __APP_HR_H */
