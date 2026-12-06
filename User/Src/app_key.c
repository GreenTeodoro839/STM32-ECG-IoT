#include "app_key.h"
#include "ch455.h"    /* 官方例程库（User/CH455） */
#include "myiic.h"      /* 官方例程库（User/IIC）：IIC_Init */
#include "delay.h"
#include "stm32f4xx_hal.h"

static volatile uint8_t s_key_pending;

void HAL_GPIO_EXTI_Callback(uint16_t gpio_pin)
{
    if (gpio_pin == GPIO_PIN_13)
        s_key_pending = 1;
}

/* ---------------- 事件队列（仅 Task_UI 读写） ---------------- */
#define KEY_QUEUE_SIZE    8u

static KeyMsg_t s_queue[KEY_QUEUE_SIZE];
static uint8_t   s_qHead = 0, s_qTail = 0;

static void key_queue_push(uint8_t event, uint8_t key)
{
    uint8_t next = (uint8_t)((s_qHead + 1u) % KEY_QUEUE_SIZE);
    if (next == s_qTail)
        return;                           /* 满则丢弃最新事件 */
    s_queue[s_qHead].event = event;
    s_queue[s_qHead].key   = key;
    s_qHead = next;
}

uint8_t App_Key_Get(KeyMsg_t *msg)
{
    if (s_qTail == s_qHead)
        return 0;
    *msg = s_queue[s_qTail];
    s_qTail = (uint8_t)((s_qTail + 1u) % KEY_QUEUE_SIZE);
    return 1;
}

/* ---------------- 任务与初始化 ---------------- */
void App_Key_Task(void)
{
    /* 原子地取走通知，读取总线时允许中断记录下一次通知。 */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint8_t pending = s_key_pending;
    s_key_pending = 0;
    __set_PRIMASK(primask);

    if (pending)
    {
        /* 例程键值 0~15 -> 键号 1~16 */
        key_queue_push(KEY_EVENT_PRESS, (uint8_t)(CH455_Key_Read() + 1u));
    }
}

void App_Key_Init(void)
{
    delay_ms(100);   /* 例程要求：CH455 上电稳定时间 */
    IIC_Init();      /* 例程：PC14=SCL、PC15=SDA 推挽 + 方向切换 */
    CH455_init();    /* 清空数码管，开启显示及键盘扫描 */
    s_qHead = s_qTail = 0;
}
