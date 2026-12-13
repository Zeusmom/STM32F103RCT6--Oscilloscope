#include "lvgl_port.h"

#include "lvgl.h"
#include "lcd.h"

#define LVGL_DRAW_BUF_ROWS  10u
#define LVGL_DRAW_BUF_LEN   (LCD_WIDTH * LVGL_DRAW_BUF_ROWS)

static lv_color_t s_draw_buf[LVGL_DRAW_BUF_LEN];

static void lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area,
                          lv_color_t *colors)
{
  uint16_t w = (uint16_t)(area->x2 - area->x1 + 1);
  uint16_t h = (uint16_t)(area->y2 - area->y1 + 1);

  /* LCD_PushPixels 在每行 DMA 完成后才返回，单缓冲可以安全复用 */
  LCD_PushPixels((uint16_t)area->x1, (uint16_t)area->y1, w, h,
                 (const uint16_t *)colors);
  lv_disp_flush_ready(drv);
}

void LvglPort_Init(void)
{
  static lv_disp_draw_buf_t draw_buf;
  static lv_disp_drv_t disp_drv;

  lv_init();

  lv_disp_draw_buf_init(&draw_buf, s_draw_buf, NULL, LVGL_DRAW_BUF_LEN);
  lv_disp_drv_init(&disp_drv);
  disp_drv.draw_buf = &draw_buf;
  disp_drv.flush_cb = lvgl_flush_cb;
  disp_drv.hor_res = LCD_WIDTH;
  disp_drv.ver_res = LCD_HEIGHT;
  (void)lv_disp_drv_register(&disp_drv);
}
