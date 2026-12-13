#ifndef LVGL_PORT_H_
#define LVGL_PORT_H_

/* 初始化 LVGL、320x10 单缓冲和 ST7789 显示驱动；仅在 LcdTask 中调用 */
void LvglPort_Init(void);

#endif /* LVGL_PORT_H_ */
