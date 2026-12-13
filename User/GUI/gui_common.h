#ifndef GUI_COMMON_H_
#define GUI_COMMON_H_

#include "lvgl.h"
#include "lcd.h"

/* LVGL 使用正常 RGB 色值；ST7789 反显与字节序统一由 LCD flush 驱动处理 */
#define GUI_BG        lv_color_hex(0xE8ECF0)
#define GUI_PANEL     lv_color_hex(0xFFFFFF)
#define GUI_FRAME     lv_color_hex(0x969EA6)
#define GUI_TEXT      lv_color_hex(0x1E2228)
#define GUI_TEXT_DIM  lv_color_hex(0x6E767E)
#define GUI_ACCENT    lv_color_hex(0x0078C8)
#define GUI_OK        lv_color_hex(0x00965A)
#define GUI_WARN      lv_color_hex(0xD23C28)

#endif /* GUI_COMMON_H_ */
