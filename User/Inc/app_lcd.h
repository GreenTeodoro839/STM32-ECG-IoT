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
 * @brief  把循环缓冲里的一整段采样画到坐标系里（滚动显示）
 * @param  vbuf   采样缓冲（12 bit 右对齐，0 ~ 4095），DMA 循环模式
 * @param  total  缓冲总长度
 * @param  start  最老一个采样在缓冲中的下标
 * @param  t0     这段数据的起始时刻（秒）
 * @param  color  曲线颜色
 */
void App_LCD_DrawWave(const uint16_t *vbuf, uint16_t total,
                      uint16_t start, float t0, uint16_t color);

#endif /* __APP_LCD_H */
