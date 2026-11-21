/**
  ******************************************************************************
  * @file    wave_out.h
  * @brief   DAC 波形输出模块对外接口
  ******************************************************************************
  */
#ifndef __WAVE_OUT_H
#define __WAVE_OUT_H

#ifdef __cplusplus
extern "C" {
#endif

/* 启动 DAC 波形输出：main() 初始化阶段调用一次即可。
   之后 DMA 循环搬运、TIM6 定时触发，全部由硬件完成，不占用 CPU、不产生中断。 */
void WaveOut_Start(void);

#ifdef __cplusplus
}
#endif

#endif /* __WAVE_OUT_H */
