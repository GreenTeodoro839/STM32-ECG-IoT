#ifndef __APP_LCD_H
#define __APP_LCD_H

#include <stdint.h>

/**
 * @brief  初始化 LCD：延时库、屏幕复位序列、清屏为白底
 * @note   不画坐标轴，坐标轴由 App_LCD_DrawAxes 完成
 */
void App_LCD_Init(void);

/**
 * @brief  在白底上画坐标系：横轴 t/s（0 ~ 2.0 s），纵轴 U/V（0 ~ 3.3 V）
 * @note   轴线带箭头，刻度间隔横轴 0.5 s、纵轴 0.5 V，均为黑色
 */
void App_LCD_DrawAxes(void);

/**
 * @brief  实时画笔：把 newest_idx 之前还没画的采样逐个画上去（示波器扫描式）
 * @param  newest_idx  最新已写入的采样下标（来自 App_ADC_NewestIndex()）
 * @note   笔尖从左到右扫过 2 s（正好一整圈缓冲），到头后回到最左重新扫描；
 *         每进入新的一列，先把上一轮扫描留在该列的旧曲线擦掉，坐标轴不受影响；
 *         主循环里反复调用即可，笔会自动追上 DMA 的写入位置
 */
void App_LCD_PlotLive(uint16_t newest_idx);

/**
  * @brief  在左侧状态条显示心率："HR" + 红色数字 + "bpm"
  * @param  bpm  30~200；0 显示 "--"（尚未测得有效值）
  * @note   只在数值变化时调用，白底重写不留残影，不碰绘图区
  */
void App_LCD_ShowHR(uint16_t bpm);

#endif /* __APP_LCD_H */
