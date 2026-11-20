#include "app_adc.h"
#include "app_data.h"
#include "main.h"
#include "adc.h"
#include "tim.h"
#include <string.h>

void App_ADC_Start(void)
{
  memset(g_adc1_data, 0, sizeof(g_adc1_data));
  HAL_ADC_Start_DMA(&hadc1, (uint32_t *)g_adc1_data, ADC_DATA_LENGTH);
  /* 计数器预装到 Period，使能后立刻溢出产生第一个 TRGO，马上开始采样 */
  __HAL_TIM_SetCounter(&htim3, htim3.Init.Period);
  HAL_TIM_Base_Start(&htim3);
}

uint16_t App_ADC_NewestIndex(void)
{
  static uint8_t primed = 0;    /* 应对上电后第一个采样还没进缓冲的情况 */
  int32_t written;

  if (hadc1.DMA_Handle == NULL) return 0;

  /* NDTR 从 2000 递减，反推出已写入的个数（循环模式下对一圈取模） */
  written = (int32_t)ADC_DATA_LENGTH -
            (int32_t)__HAL_DMA_GET_COUNTER(hadc1.DMA_Handle);

  if (written <= 0)
  {
    if (!primed) return 0;       /* 第一个采样还没来，画笔原地等待 */
    written += ADC_DATA_LENGTH; /* 刚绕回：上一圈 2000 个都已写入 */
  }
  primed = 1;

  return (uint16_t)(written - 1);
}
