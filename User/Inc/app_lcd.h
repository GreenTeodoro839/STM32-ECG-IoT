#ifndef __APP_LCD_H
#define __APP_LCD_H

#include <stdint.h>

/**
 * @brief  初始化 LCD：延时库、屏幕复位序列、清屏为白底
 * @note   不画坐标轴，坐标轴由 App_LCD_DrawAxes 完成
 */
void App_LCD_Init(void);

/**
 * @brief  在白底上画坐标系：横轴表示"距今 t 秒"（0 在最右），纵轴 U/V（0 ~ 3.3 V）
 * @note   轴线带箭头，刻度间隔横轴 0.5 s、纵轴 0.5 V，均为黑色；
 *         滚动重画只碰绘图区内部，轴线/刻度/轴名不会被曲线刷掉
 */
void App_LCD_DrawAxes(void);

/**
 * @brief  实时滚动显示：波形逐渐向左平移，最新采样固定在最右一列
 * @param  newest_idx  最新已写入的采样下标（来自 App_ADC_NewestIndex()）
 * @note   屏幕始终显示最近一整圈缓冲（2 s）；每积累若干个采样重画一帧，
 *         帧内逐列只重写范围有变化的像素（整块 SPI 连写），
 *         主循环里反复调用即可，攒不够一帧时立即返回
 */
void App_LCD_PlotLive(uint16_t newest_idx);

/**
  * @brief  在左侧状态条显示心率："HR" + 红色数字 + "bpm"
  * @param  bpm  30~200；0 显示 "--"（尚未测得有效值）
  * @note   只在数值变化时调用，白底重写不留残影，不碰绘图区
  */
void App_LCD_ShowHR(uint16_t bpm);

#endif /* __APP_LCD_H */
