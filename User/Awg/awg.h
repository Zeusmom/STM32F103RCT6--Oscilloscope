#ifndef AWG_H_
#define AWG_H_

#include <stdint.h>

/*
 * 简易信号发生器：PA4(DAC_OUT1) + TIM5 TRGO + DMA2_CH3 循环搬运波形表。
 *
 * CubeMX 已配置：DAC 触发源 T5_TRGO、输出缓冲关闭、DMA2_CH3 Circular/HalfWord。
 * TIM5 PSC 固定为 71（1MHz 计数），改频率只改 ARR：
 *   ARR = 1MHz / (频率 × 每周期点数) - 1
 *
 * 幅度由板上 AWG 滚轮（模拟电位器）决定，MCU 只能设波形与频率。
 * 频率上限：正弦 5kHz、三角 10kHz、方波 50kHz。
 */

/* 初始化 DAC 并输出 0V（关闭状态），调度器启动前调用 */
void Awg_Init(void);

/* wave: 0 OFF, 1 Sin, 2 Triangle, 3 Square */
void Awg_SetWave(uint8_t wave);

/* 频率（Hz），内部按当前波形上限截断 */
void Awg_SetFreq(uint32_t hz);

#endif /* AWG_H_ */
