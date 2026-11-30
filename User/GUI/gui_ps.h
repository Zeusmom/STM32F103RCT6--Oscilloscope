#ifndef GUI_PS_H_
#define GUI_PS_H_

#include <stdint.h>

/* 稳压电源读数：整页/静态层重绘 */
void Ps_Repaint(void);

/* 稳压电源读数：局部刷新（mv 为输出电压，mV） */
void Ps_Update(int32_t mv, uint8_t valid);

#endif /* GUI_PS_H_ */
