#include "delay.h"
#include "cmsis_os2.h"
#include "stm32f4xx_hal.h"

void delay_us(uint32_t us)
{
  if (us == 0U)
    return;

  /* HAL_InitTick() 启动的 TIM7 以 1 MHz 向上计数。
     多等一格，补偿开始读取 CNT 时当前微秒已经过去的部分。 */
  const uint32_t period = TIM7->ARR + 1U;
  uint32_t previous = TIM7->CNT;
  uint64_t remaining = (uint64_t)us + 1U;

  for (;;)
  {
    const uint32_t now = TIM7->CNT;
    /* 抢占期间若漏读整圈，只会延长等待时间。 */
    const uint32_t elapsed = (now >= previous) ? now - previous : period - previous + now;
    if (elapsed >= remaining)
      return;

    remaining -= elapsed;
    previous = now;
  }
}

void delay_ms(uint16_t ms)
{
  if (ms == 0U)
    return;

  if (__get_IPSR() != 0U || __get_PRIMASK() != 0U ||
      __get_BASEPRI() != 0U || __get_FAULTMASK() != 0U)
  {
    /* 中断上下文或屏蔽中断时，TIM7 的计数器仍在运行。 */
    delay_us((uint32_t)ms * 1000U);
  }
  else if (osKernelGetState() == osKernelRunning)
  {
    const uint32_t ticks = (uint32_t)(((uint64_t)ms * osKernelGetTickFreq() + 999U) / 1000U);
    /* 调用可能紧邻下一次 tick，多等一拍以保证最短等待时间。 */
    (void)osDelay(ticks + 1U);
  }
  else
  {
    HAL_Delay(ms);
  }
}
