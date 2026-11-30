#ifndef GUI_COMMON_H_
#define GUI_COMMON_H_

#include "lcd.h"

/*
 * GUI 统一调色板。
 * 反显面板：颜色参数写“肉眼想看到的颜色”，由 LCD_RGB565_INV 换算成发送值。
 * 所有 GUI 模块只用这里的颜色，不要直接写数值。
 */
#define GUI_BG        LCD_RGB565_INV(232, 236, 240)   /* 页面底色 */
#define GUI_PANEL     LCD_RGB565_INV(255, 255, 255)   /* 面板/标签底 */
#define GUI_FRAME     LCD_RGB565_INV(150, 158, 166)   /* 边框、网格 */
#define GUI_TEXT      LCD_RGB565_INV(30, 34, 40)      /* 正文 */
#define GUI_TEXT_DIM  LCD_RGB565_INV(110, 118, 126)   /* 次要文字 */
#define GUI_ACCENT    LCD_RGB565_INV(0, 120, 200)     /* 高亮 */
#define GUI_OK        LCD_RGB565_INV(0, 150, 90)      /* 正常 */
#define GUI_WARN      LCD_RGB565_INV(210, 60, 40)     /* 警告 */

/* 8x16 字库的字符格尺寸 */
#define GUI_CHAR_W    8u
#define GUI_CHAR_H    16u

#endif /* GUI_COMMON_H_ */
