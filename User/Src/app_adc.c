#include "app_adc.h"
#include "app_data.h"
#include "main.h"
#include "adc.h"
#include "tim.h"
#include <string.h>

/* 前半缓冲刚填满：最老的数据在后半缓冲开头 */
void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
    g_adc1_event = 1;
}

/* 整圈刚填满：最老的数据绕回到缓冲开头 */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
    g_adc1_event = 2;
}

void App_ADC_Start(void)
{
  memset(g_adc1_data, 0, sizeof(g_adc1_data));
  HAL_ADC_Start_DMA(&hadc1, (uint32_t *)g_adc1_data, ADC_DATA_LENGTH);
  /* 计数器预装到 Period，使能后立刻溢出产生第一个 TRGO，马上开始采样 */
  __HAL_TIM_SetCounter(&htim3, htim3.Init.Period);
  HAL_TIM_Base_Start(&htim3);
}

uint8_t App_ADC_GetEvent(void)
{
  uint8_t ev = g_adc1_event;
  g_adc1_event = 0;
  return ev;
}
