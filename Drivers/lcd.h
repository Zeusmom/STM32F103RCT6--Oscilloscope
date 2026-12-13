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

/*
 * 反显面板（INVON）专用：参数写“想看到的颜色”，返回值是应发送的值。
 * 面板对每个通道取反：R' = 31-R，G' = 63-G，B' = 31-B，所以发送值 = ~RGB565。
 */
#define LCD_RGB565_INV(r, g, b)  ((uint16_t)~LCD_RGB565((r), (g), (b)))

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

/* LVGL 刷新接口：推送左上角原点、未反显的 RGB565 矩形像素块 */
void LCD_PushPixels(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                    const uint16_t *colors);

/* ==========================================================================
 * 数学坐标接口（第一象限：原点在左下角，x 向右，y 向上）
 *   - 下面的 Up 函数全部用这套坐标，y 传的是“形状底边所在高度”
 *   - 屏幕原点仍在左上角，由这些函数内部换算：screen_y = LCD_HEIGHT - 1 - y_up
 * ========================================================================== */

static inline uint16_t LCD_ToScreenY(uint16_t y_up)
{
  return (uint16_t)(LCD_HEIGHT - 1u - y_up);
}

static inline void LCD_DrawPixelUp(uint16_t x, uint16_t y_up, uint16_t color)
{
  if (y_up >= LCD_HEIGHT)
  {
    return;
  }
  LCD_DrawPixel(x, LCD_ToScreenY(y_up), color);
}

/* y_bottom：矩形底边的 y（向上方向），矩形向上延伸 h 像素 */
static inline void LCD_FillRectUp(uint16_t x, uint16_t y_bottom, uint16_t w,
                                  uint16_t h, uint16_t color)
{
  if ((y_bottom >= LCD_HEIGHT) || (w == 0u) || (h == 0u))
  {
    return;
  }
  if (h > (uint16_t)(LCD_HEIGHT - y_bottom))
  {
    h = (uint16_t)(LCD_HEIGHT - y_bottom);
  }
  LCD_FillRect(x, (uint16_t)(LCD_HEIGHT - y_bottom - h), w, h, color);
}

static inline void LCD_DrawHLineUp(uint16_t x, uint16_t y, uint16_t w, uint16_t color)
{
  LCD_FillRectUp(x, y, w, 1u, color);
}

static inline void LCD_DrawVLineUp(uint16_t x, uint16_t y_bottom, uint16_t h, uint16_t color)
{
  LCD_FillRectUp(x, y_bottom, 1u, h, color);
}

static inline void LCD_DrawRectUp(uint16_t x, uint16_t y_bottom, uint16_t w,
                                  uint16_t h, uint16_t color)
{
  if ((w < 2u) || (h < 2u))
  {
    return;
  }
  LCD_DrawHLineUp(x, y_bottom, w, color);
  LCD_DrawHLineUp(x, (uint16_t)(y_bottom + h - 1u), w, color);
  LCD_DrawVLineUp(x, y_bottom, h, color);
  LCD_DrawVLineUp((uint16_t)(x + w - 1u), y_bottom, h, color);
}

static inline void LCD_DrawLineUp(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                                  uint16_t color)
{
  LCD_DrawLine(x0, (int16_t)((int16_t)(LCD_HEIGHT - 1u) - y0),
               x1, (int16_t)((int16_t)(LCD_HEIGHT - 1u) - y1), color);
}

/* y_bottom：16 像素高字符格的底边 */
static inline void LCD_DrawStringUp(uint16_t x, uint16_t y_bottom, const char *str,
                                    uint16_t fg, uint16_t bg)
{
  if ((y_bottom + 16u) > LCD_HEIGHT)
  {
    return;
  }
  LCD_DrawString(x, (uint16_t)(LCD_HEIGHT - y_bottom - 16u), str, fg, bg);
}

#endif /* LCD_H_ */
