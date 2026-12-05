#include "app_main.h"
#include "cmsis_os2.h"
#include "app_adc.h"
#include "app_hr.h"
#include "app_key.h"
#include "app_lcd.h"
#include "app_seg.h"

/**
  * @brief  MainTask 的任务体：原 main.c 的 while(1) 主循环，处理逻辑原样搬过来
  * @param  argument  任务参数，未使用
  * @note   每一步仍然是不阻塞的增量处理：按键事件入队、心率检测追平新采样、
  *         心率变了才重写显示、攒够一帧采样才重画曲线。一轮做完 osDelay(1)
  *         睡到下一个 tick（1 ms）：把 CPU 让给空闲任务和定时器服务任务，
  *         轮询节奏也正好和 1 kHz 采样对齐
  */
void App_Main_Thread(void *argument)
{
  static uint16_t s_hr_shown = 0;   /* 屏上当前显示的心率，变化才重写 */

  for (;;)
  {
    uint16_t newest = App_ADC_NewestIndex();

    /* CH455 键盘：例程库 EXTI 回调读键码，这里转成事件入队 */
    App_Key_Task();

    /* 心率检测：同样追着 DMA 走，测得结果写进左侧状态条 */
    App_HR_Task(newest);
    uint16_t hr = App_HR_GetBPM();
    if (hr != s_hr_shown)
    {
      s_hr_shown = hr;
      App_LCD_ShowHR(hr);
      App_Seg_ShowHR(hr);        /* 数码管同步：第一位灭，后三位显示心率 */
    }

    /* 实时滚动显示：攒够一帧采样就把整窗曲线左移重画，最新点在最右 */
    App_LCD_PlotLive(newest);

    osDelay(1);
  }
}
