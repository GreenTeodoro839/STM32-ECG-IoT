#ifndef __APP_ADC_H
#define __APP_ADC_H

#include <stdint.h>

/**
 * @brief  启动 ADC1 + DMA 循环采样（TIM3 TRGO 触发，1 kHz）
 * @note   数据直接写入 g_adc1_data，半缓冲/整圈填满时置 g_adc1_event
 */
void App_ADC_Start(void);

/**
 * @brief  取走并清除当前事件
 * @retval 0 = 无事件，1 = 前半缓冲刚填满（最老数据在下标 ADC_DATA_LENGTH/2），
 *         2 = 整圈刚填满（最老数据绕回到下标 0）
 */
uint8_t App_ADC_GetEvent(void);

#endif /* __APP_ADC_H */
