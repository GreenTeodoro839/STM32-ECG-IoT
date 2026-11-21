#ifndef _APP_KEY_H
#define _APP_KEY_H

#include <stdint.h>

/*
 * CH455 4×4 矩阵键盘事件层
 * 引脚：PC13=INT#(EXTI13 下降沿)  PC14=SCL  PC15=SDA(开漏)
 * 布局：SEG0~3 自上而下 = 第 1~4 行，DIG0~3 自左向右 = 第 1~4 列，
 *       键号 = 行*4 + 列 + 1，即第一行 1~4、第二行 5~8……共 16 键。
 *
 * 用法：App_Key_Init() 初始化后，主循环里反复调 App_Key_Task()；
 *       用 App_Key_Get() 取事件（返回 1 表示取到）。
 *       按下事件由 INT# 中断触发读取键码；释放由 Task 内部
 *       每 10ms 轮读键码、检测位6 变 0 得到。
 */

#define KEY_EVENT_PRESS      1u
#define KEY_EVENT_RELEASE    0u

/* 键号 = 键盘上标注的数字，1~16 */
enum {
    KEY_1 = 1,  KEY_2,  KEY_3,  KEY_4,      /* 第一行 */
    KEY_5,      KEY_6,  KEY_7,  KEY_8,      /* 第二行 */
    KEY_9,      KEY_10, KEY_11, KEY_12,     /* 第三行 */
    KEY_13,     KEY_14, KEY_15, KEY_16      /* 第四行 */
};

typedef struct {
    uint8_t event;   /* KEY_EVENT_PRESS / KEY_EVENT_RELEASE */
    uint8_t key;     /* 键号 1~16，即键盘上标注的数字 */
} KeyMsg_t;

void    App_Key_Init(void);
void    App_Key_Task(void);
uint8_t App_Key_Get(KeyMsg_t *msg);   /* 1=取到事件，0=队列空 */

#endif
