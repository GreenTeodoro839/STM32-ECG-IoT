#ifndef _APP_KEY_H
#define _APP_KEY_H

#include <stdint.h>

/*
 * CH455 4×4 矩阵键盘事件层
 * 底层直接使用官方例程库：User/CH455/ch455.c（命令与键码映射）、
 * User/IIC/myiic.c（两线位操作）。引脚与例程一致：
 * PC13=INT#（EXTI13 下降沿）  PC14=SCL  PC15=SDA。
 * 键号 1~16 = 键盘标注数字（第一行 1~4……第四行 13~16）。
 *
 * 用法：Task_UI 调用 App_Key_Init() 后反复调用 App_Key_Task()，
 *       同一任务可用 App_Key_Get() 取事件（返回 1 表示取到）。
 *       EXTI 回调只记录通知，Task_UI 读取键码并入队。
 * 注意：目前只产出按下事件（例程键码映射不区分释放码，
 *       需要长按/释放检测时再扩展）。
 */

#define KEY_EVENT_PRESS      1u

/* 键号 = 键盘上标注的数字，1~16 */
enum {
    KEY_1 = 1,  KEY_2,  KEY_3,  KEY_4,      /* 第一行 */
    KEY_5,      KEY_6,  KEY_7,  KEY_8,      /* 第二行 */
    KEY_9,      KEY_10, KEY_11, KEY_12,     /* 第三行 */
    KEY_13,     KEY_14, KEY_15, KEY_16      /* 第四行 */
};

typedef struct {
    uint8_t event;   /* 目前只有 KEY_EVENT_PRESS */
    uint8_t key;     /* 键号 1~16 */
} KeyMsg_t;

void    App_Key_Init(void);
void    App_Key_Task(void);
uint8_t App_Key_Get(KeyMsg_t *msg);   /* 1=取到事件，0=队列空 */

#endif
