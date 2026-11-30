#ifndef GUI_DMM_H_
#define GUI_DMM_H_

#include <stdint.h>

/*
 * DMM 读数标签（底栏左侧，右侧留给按键区）。
 * 所有函数在 LcdTask 上下文调用，内部不做任何阻塞。
 */

/* 静态层：画标签底框、边框和占位值 */
void Dmm_Repaint(void);

/* 动态层：量程变化时重画前缀，每次刷新只重画数值
 * value    : 电压档为微伏；电阻档为欧姆
 * range_idx: dmm_range_t（0=50V，1=10V，2=2V，3=1k，4=10k，5=100k，6=1M）
 * valid    : 0 显示 "--.----"
 */
void Dmm_Update(int32_t value, uint8_t range_idx, uint8_t valid);

#endif /* GUI_DMM_H_ */
