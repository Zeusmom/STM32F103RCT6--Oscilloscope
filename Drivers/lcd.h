/*
 * lcd.h
 * ST7789 320x240 SPI 驱动（SPI1 + DMA，无整屏帧缓存）
 */

#ifndef LCD_H_
#define LCD_H_

#include <stdint.h>
#include <stdbool.h>

/*
 * 屏幕方向：0/2 竖屏 240x320，1/3 横屏 320x240。
 * 本板软排线在右侧、横放，默认 1；若显示镜像/倒置，改成 3、2 或 0 试。
 */
#define LCD_ROTATION   1

#if (LCD_ROTATION == 0) || (LCD_ROTATION == 2)
#define LCD_WIDTH      240u
#define LCD_HEIGHT     320u
#else
#define LCD_WIDTH      320u
#define LCD_HEIGHT     240u
#endif

/* 行缓冲最多一行像素数 */
#define LCD_LINE_MAX   320u

#define LCD_RGB565(r, g, b)  ((uint16_t)((((uint16_t)(r) & 0xF8u) << 8) | \
                                         (((uint16_t)(g) & 0xFCu) << 3) | \
                                         ((uint16_t)(b) >> 3)))

#define LCD_BLACK      0x0000u
#define LCD_WHITE      0xFFFFu
#define LCD_RED        0xF800u
#define LCD_GREEN      0x07E0u
#define LCD_BLUE       0x001Fu
#define LCD_CYAN       0x07FFu
#define LCD_MAGENTA    0xF81Fu
#define LCD_YELLOW     0xFFE0u
#define LCD_ORANGE     0xFD20u
#define LCD_GRAY       0x8410u
#define LCD_DARKGRAY   0x4208u

/* 初始化（含复位、ST7789 寄存器序列），必须在 FreeRTOS 任务中调用 */
void LCD_Init(void);

void LCD_Backlight(bool on);

void LCD_Clear(uint16_t color);
void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);
void LCD_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color);
void LCD_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color);
void LCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void LCD_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
void LCD_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);

/*
 * 实时刷新接口：
 *   1. 往 LCD_GetLineBuffer() 返回的缓冲（RGB565，最多 LCD_WIDTH 像素）写一行；
 *   2. 调 LCD_PushLine(x, y, w) 把该行推送到屏幕指定位置。
 * 波形刷新只更新变化的区域，避免整屏重画。
 */
uint16_t *LCD_GetLineBuffer(void);
void LCD_PushLine(uint16_t x, uint16_t y, uint16_t w);

#endif /* LCD_H_ */
