#ifndef __APP_ADC_H
#define __APP_ADC_H

#include <stdint.h>

/**
 * @brief  启动 ADC1 + DMA 循环采样（TIM3 TRGO 触发，1 kHz）
 * @note   数据直接写入 g_adc1_data，循环往复填满一圈又一圈
 */
void App_ADC_Start(void);

/**
 * @brief  查询 DMA 当前最新已写入的采样下标（供实时绘图轮询用）
 * @retval 0 ~ ADC_DATA_LENGTH-1，最新一个采样在缓冲中的位置
 * @note   直接读 DMA 剩余传输计数 NDTR 反推，不进中断不加标志
 */
uint16_t App_ADC_NewestIndex(void);

#endif /* __APP_ADC_H */
