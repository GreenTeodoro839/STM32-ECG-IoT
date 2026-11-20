#ifndef __APP_DATA_H
#define __APP_DATA_H

#include <stdint.h>

/* 2000 点 @ 1 kHz = 2 s，正好一屏（TIM3: 90MHz/(99+1)/(899+1) = 1 kHz） */
#define ADC_DATA_LENGTH   2000
#define ADC_SAMPLE_HZ     1000.0f

/* ADC 采样缓冲（12 bit 右对齐，0 ~ 4095），DMA 循环模式直接写入 */
extern uint16_t g_adc1_data[ADC_DATA_LENGTH];

/* 半传输/整圈传输事件：0 = 无，1 = 前半缓冲刚填满，2 = 整圈刚填满 */
extern volatile uint8_t g_adc1_event;

#endif /* __APP_DATA_H */
