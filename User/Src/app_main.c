#include "app_main.h"
#include "app_adc.h"
#include "app_hr.h"
#include "app_key.h"
#include "app_lcd.h"
#include "app_seg.h"
#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os2.h"
#include <stdbool.h>

typedef struct {
  uint16_t newest;
  uint16_t bpm;
  bool buffer_full;
} EcgSnapshot;

static EcgSnapshot s_ecg;

void App_ECG_Thread(void *argument)
{
  (void)argument;
  EcgSnapshot snapshot = {0};

  App_ADC_Start();
  for (;;)
  {
    const uint16_t newest = App_ADC_NewestIndex();
    App_HR_Task(newest);

    /* 在采集任务记录首圈回绕，界面初始化期间也能跟踪。 */
    snapshot.buffer_full = snapshot.buffer_full || (newest < snapshot.newest);
    snapshot.newest = newest;
    snapshot.bpm = App_HR_GetBPM();

    taskENTER_CRITICAL();
    s_ecg = snapshot;
    taskEXIT_CRITICAL();

    osDelay(1);
  }
}

void App_UI_Thread(void *argument)
{
  (void)argument;
  uint16_t hr_shown = 0;

  App_LCD_Init();
  App_LCD_DrawAxes();
  App_LCD_ShowHR(hr_shown);
  App_Key_Init();
  App_Seg_ShowHR(hr_shown);

  for (;;)
  {
    App_Key_Task();

    taskENTER_CRITICAL();
    const EcgSnapshot snapshot = s_ecg;
    taskEXIT_CRITICAL();

    if (snapshot.bpm != hr_shown)
    {
      hr_shown = snapshot.bpm;
      App_LCD_ShowHR(hr_shown);
      App_Seg_ShowHR(hr_shown);
    }

    if (snapshot.buffer_full)
      App_LCD_PlotLive(snapshot.newest);

    osDelay(1);
  }
}
