#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "lcd.h"
#include "lcd_task.h"

#define LCD_TASK_STACK_WORDS    384u
#define LCD_TASK_PRIORITY       1u

#define DEMO_BG         0x0841u                  /* 深蓝黑，接近示波器背景 */
#define DEMO_TRACK      0x2104u

#define DEMO_CURSOR_X0  12u
#define DEMO_CURSOR_Y   218u
#define DEMO_CURSOR_STEP 12u
#define DEMO_CURSOR_NUM 24u

static const uint16_t s_bars[8] =
{
  LCD_WHITE, LCD_YELLOW, LCD_CYAN, LCD_GREEN,
  LCD_MAGENTA, LCD_RED, LCD_BLUE, LCD_BLACK
};

static void lcd_draw_demo(void)
{
  uint16_t i;
  uint16_t x;
  uint16_t y;

  LCD_Clear(DEMO_BG);

  /* 顶栏 */
  LCD_FillRect(0u, 0u, LCD_WIDTH, 20u, LCD_BLUE);
  LCD_DrawString(6u, 1u, "ST7789 320x240  SPI1 18MHz", LCD_WHITE, LCD_BLUE);

  /* 彩条 */
  for (i = 0u; i < 8u; i++)
  {
    LCD_FillRect((uint16_t)(8u + i * 38u), 26u, 36u, 56u, s_bars[i]);
  }

  /* 网格（模拟示波器刻度） */
  LCD_DrawRect(8u, 90u, 304u, 112u, LCD_DARKGRAY);
  for (x = 46u; x < 312u; x = (uint16_t)(x + 38u))
  {
    LCD_DrawVLine(x, 90u, 112u, LCD_DARKGRAY);
  }
  for (y = 112u; y < 202u; y = (uint16_t)(y + 22u))
  {
    LCD_DrawHLine(8u, y, 304u, LCD_DARKGRAY);
  }

  /* 三角波，演示波形绘制 */
  for (x = 12u; x < 308u; x = (uint16_t)(x + 2u))
  {
    int16_t d = (int16_t)(((x / 8u) % 8u)) - 4;
    int16_t wy = (int16_t)(146 + d * 8);
    LCD_DrawVLine(x, (uint16_t)wy, 2u, LCD_CYAN);
  }

  /* 底部滚动条，演示局部刷新 */
  LCD_FillRect(8u, 210u, 304u, 24u, DEMO_TRACK);
}

void LcdTask(void *pvParameters)
{
  TickType_t last_wake;
  uint16_t pos = 0u;
  uint16_t old_x;
  uint16_t new_x;

  (void)pvParameters;

  LCD_Init();
  LCD_Backlight(true);

  lcd_draw_demo();

  old_x = DEMO_CURSOR_X0;
  LCD_FillRect(old_x, DEMO_CURSOR_Y, 8u, 8u, LCD_CYAN);

  last_wake = xTaskGetTickCount();

  for (;;)
  {
    /* 只重绘光标原位置和新位置，不动静态界面 */
    LCD_FillRect(old_x, DEMO_CURSOR_Y, 8u, 8u, DEMO_TRACK);

    pos = (uint16_t)((pos + 1u) % DEMO_CURSOR_NUM);
    new_x = (uint16_t)(DEMO_CURSOR_X0 + pos * DEMO_CURSOR_STEP);

    LCD_FillRect(new_x, DEMO_CURSOR_Y, 8u, 8u, LCD_CYAN);
    old_x = new_x;

    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(80));
  }
}

void LcdTask_Start(void)
{
  if (xTaskCreate(LcdTask, "LcdTask", LCD_TASK_STACK_WORDS, NULL,
                  LCD_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }
}
