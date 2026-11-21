#include "app_key.h"
#include "main.h"      /* HAL / GPIO 定义 */
#include "delay.h"     /* delay_us（SysTick 读数式，不影响 HAL_GetTick） */

/* ---------------- 引脚（PC13=INT#, PC14=SCL, PC15=SDA） ---------------- */
#define CH455_INT_PORT   GPIOC
#define CH455_INT_PIN    GPIO_PIN_13
#define CH455_SCL_PORT   GPIOC
#define CH455_SCL_PIN    GPIO_PIN_14
#define CH455_SDA_PORT   GPIOC
#define CH455_SDA_PIN    GPIO_PIN_15

/* ---------------- CH455 命令字（WCH 官方例程定义） ----------------
 * 写命令分两字节送出：字节1=((cmd>>7)&0x3E)|0x40，字节2=cmd 低8位。
 * 读键码命令字节1=0x4F，随后读回 1 字节键码。                      */
#define CH455_I2C_ADDR1   0x0400u   /* 命令字节1 的基地址位 */
#define CH455_I2C_MASK    0x003Eu   /* 命令字节1 的命令码掩码 */
#define CH455_BIT_ENABLE  0x0001u   /* 打开键盘扫描（及显示驱动） */
#define CH455_SYSOFF      0x0400u   /* 系统关闭 */
#define CH455_SYSON       (CH455_SYSOFF | CH455_BIT_ENABLE)  /* 系统开启 */
#define CH455_GET_KEY     0x0700u   /* 读按键代码命令 */

/* 键码格式：bit7=0，bit6=按下状态，bit5~3=行扫描码(SEG)，bit2=1，bit1~0=列码(DIG) */
#define KEYCODE_PRESSED   0x40u
#define KEYCODE_VALID     0x04u

/* ---------------- 内部状态 ---------------- */
#define KEY_QUEUE_SIZE    8u

static KeyMsg_t  s_queue[KEY_QUEUE_SIZE];
static uint8_t   s_qHead = 0, s_qTail = 0;

static volatile uint8_t s_intFlag = 0;   /* EXTI13 置位 */
static uint8_t   s_held = 0;              /* 0=空闲 1=有键按住 */
static uint8_t   s_heldKey = 0;
static uint8_t   s_heldCode = 0;          /* 仅内部比对用，不对外暴露 */
static uint32_t  s_lastPoll = 0;

/* ---------------- 两线位操作 ----------------
 * SDA 配成开漏：写0拉低、写1释放（靠上拉回高），读电平直接读 IDR。
 * CH455 在 SCL 上升沿采样 SDA，下降沿送出数据（读方向）。       */

static void ch455_scl(uint8_t high)
{
    HAL_GPIO_WritePin(CH455_SCL_PORT, CH455_SCL_PIN,
                      high ? GPIO_PIN_SET : GPIO_PIN_RESET);
    delay_us(2);
}

static void ch455_sda(uint8_t high)
{
    HAL_GPIO_WritePin(CH455_SDA_PORT, CH455_SDA_PIN,
                      high ? GPIO_PIN_SET : GPIO_PIN_RESET);
    delay_us(2);
}

static void ch455_start(void)
{
    ch455_sda(1);
    ch455_scl(1);
    ch455_sda(0);      /* SCL 高期间 SDA 下降 = 起始 */
    ch455_scl(0);
}

static void ch455_stop(void)
{
    ch455_sda(0);
    ch455_scl(1);
    ch455_sda(1);      /* SCL 高期间 SDA 上升 = 停止 */
}

static void ch455_wrbyte(uint8_t dat)
{
    uint8_t i;
    for (i = 0; i < 8u; i++)
    {
        ch455_sda(dat & 0x80u ? 1 : 0);   /* SCL 低期间摆好数据位 */
        dat <<= 1;
        ch455_scl(1);                     /* 上升沿被 CH455 采样 */
        ch455_scl(0);
    }
    ch455_sda(1);                          /* 应答位恒为 1：释放 SDA 补一个时钟 */
    ch455_scl(1);
    ch455_scl(0);
}

static uint8_t ch455_rdbyte(void)
{
    uint8_t i, dat = 0;
    ch455_sda(1);                          /* 释放 SDA，交给 CH455 驱动 */
    for (i = 0; i < 8u; i++)
    {
        dat <<= 1;
        if (HAL_GPIO_ReadPin(CH455_SDA_PORT, CH455_SDA_PIN))
            dat |= 1u;
        ch455_scl(1);
        ch455_scl(0);                     /* 下降沿让 CH455 送出下一位 */
    }
    ch455_sda(1);                          /* 应答位恒为 1 */
    ch455_scl(1);
    ch455_scl(0);
    return dat;
}

static void ch455_write(uint16_t cmd)
{
    ch455_start();
    ch455_wrbyte((uint8_t)(((cmd >> 7) & CH455_I2C_MASK) | CH455_I2C_ADDR1));
    ch455_wrbyte((uint8_t)(cmd & 0x00FFu));
    ch455_stop();
}

static uint8_t ch455_read_key(void)
{
    uint8_t code;
    ch455_start();
    /* 0x0700>>7=0x0E，再套掩码、加地址和读方向位，得 0x4F */
    ch455_wrbyte((uint8_t)(((CH455_GET_KEY >> 7) & CH455_I2C_MASK)
                           | CH455_I2C_ADDR1 | 0x01u));
    code = ch455_rdbyte();
    ch455_stop();
    return code;
}

/* ---------------- 事件队列（仅主循环上下文读写） ---------------- */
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

/* ---------------- 按下 / 释放状态机 ---------------- */
/* 键码 -> 键号：SEG0~3 自上而下为第 1~4 行，DIG0~3 自左向右为第 1~4 列 */
static void key_press(uint8_t code)
{
    uint8_t row, col, key;

    if ((code & KEYCODE_VALID) == 0)
        return;                            /* 位2 恒为 1，异常码丢弃 */
    row = (uint8_t)((code >> 3) & 0x07u);  /* SEG 行扫描码 */
    col = (uint8_t)((code >> 1) & 0x03u);  /* DIG 列扫描码 */
    if (row > 3u)
        return;                            /* 本键盘只有 4 行（SEG0~3） */
    key = (uint8_t)(row * 4u + col + 1u);  /* 1~16，按键盘标注编号 */

    if (s_held && s_heldKey != key)
        key_queue_push(KEY_EVENT_RELEASE, s_heldKey);  /* 换键：补旧键抬起 */

    s_held = 1;
    s_heldKey = key;
    s_heldCode = code;
    s_lastPoll = HAL_GetTick();
    key_queue_push(KEY_EVENT_PRESS, key);
}

static void key_release(void)
{
    if (s_held)
    {
        key_queue_push(KEY_EVENT_RELEASE, s_heldKey);
        s_held = 0;
    }
}

void App_Key_Task(void)
{
    uint8_t code;

    /* 按下：EXTI 置标志后尽快读键码（读键码会使 INT# 回高） */
    if (s_intFlag)
    {
        s_intFlag = 0;
        code = ch455_read_key();
        if (code & KEYCODE_PRESSED)
            key_press(code);
    }

    /* 释放：按住期间每 10ms 轮读键码，位6 变 0 即释放 */
    if (s_held && (HAL_GetTick() - s_lastPoll) >= 10u)
    {
        s_lastPoll = HAL_GetTick();
        code = ch455_read_key();
        if (code & KEYCODE_PRESSED)
        {
            if (code != s_heldCode)
                key_press(code);           /* 键值变了：当作新按下 */
        }
        else
        {
            key_release();
        }
    }
}

/* ---------------- 初始化 ---------------- */
void App_Key_Init(void)
{
    GPIO_InitTypeDef g = {0};
    uint8_t i;

    /* CubeMX 生成的是推挽输出；SDA 必须开漏（读键码时 CH455 要驱动它），
     * SCL 一并改为开漏，写1即释放，靠上拉回高。放在用户代码里，
     * CubeMX 重新生成也不会丢。 */
    g.Pin = CH455_SCL_PIN | CH455_SDA_PIN;
    g.Mode = GPIO_MODE_OUTPUT_OD;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOC, &g);
    HAL_GPIO_WritePin(GPIOC, CH455_SCL_PIN | CH455_SDA_PIN, GPIO_PIN_SET);

    /* 总线挂在低电平时的恢复：最多补 9 个 SCL 让 CH455 释放 SDA */
    for (i = 0; i < 9u; i++)
    {
        if (HAL_GPIO_ReadPin(CH455_SDA_PORT, CH455_SDA_PIN))
            break;
        ch455_scl(1);
        ch455_scl(0);
    }

    /* CH455 上电默认低功耗：先关再开，启动键盘扫描（显示驱动随 SYSON 打开） */
    ch455_write(CH455_SYSOFF);
    ch455_write(CH455_SYSON);

    /* 清一次残留键码，若 INT# 恰好为低会立刻触发 EXTI，正好走正常流程 */
    ch455_read_key();
    s_intFlag = 0;
    s_held = 0;
    s_qHead = s_qTail = 0;
}

/* EXTI13 回调：只置标志，位操作和延时都不进中断 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == CH455_INT_PIN)
        s_intFlag = 1;
}
