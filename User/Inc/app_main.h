#ifndef __APP_MAIN_H
#define __APP_MAIN_H

/* CubeMX 任务入口，覆盖 freertos.c 生成的弱定义。 */
void App_ECG_Thread(void *argument);
void App_UI_Thread(void *argument);

#endif /* __APP_MAIN_H */
