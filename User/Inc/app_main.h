#ifndef __APP_MAIN_H
#define __APP_MAIN_H

/**
  * @brief  MainTask 的任务体：原 main.c 的 while(1) 主循环搬到这里，由 FreeRTOS 调度
  * @note   函数名与 CubeMX 里 MainTask 的 Entry Function 对应。CubeMX 在 freertos.c
  *         里生成的只是 __weak 空壳，这里给出真正的实现，链接时以这里为准
  */
void App_Main_Thread(void *argument);

#endif /* __APP_MAIN_H */
