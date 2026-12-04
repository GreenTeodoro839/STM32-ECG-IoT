#ifndef __APP_SEG_H
#define __APP_SEG_H

#include <stdint.h>

/**
  * @brief  数码管显示心率：第一位（最左）保持灭，后三位显示 bpm
  * @param  bpm  心率；0 显示 "--"（尚未测得有效值），超过 999 按 999 显示
  * @note   与 LCD 状态条（App_LCD_ShowHR）同语义：前导零熄灭（74 -> " 7 4"）。
  *         只在数值变化时调用，每次调用走 2~3 条 IIC 命令。
  *         第一位本模块从不写入，靠 App_Key_Init() 里 CH455_init() 的全灭保持熄灭，
  *         所以必须在 App_Key_Init() 之后调用。
  */
void App_Seg_ShowHR(uint16_t bpm);

#endif /* __APP_SEG_H */
