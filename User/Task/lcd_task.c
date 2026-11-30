#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "lcd.h"
#include "lcd_task.h"
#include "GUI/gui_common.h"
#include "GUI/gui_dmm.h"
#include "GUI/gui_ps.h"
#include "dmm_task.h"

#define LCD_TASK_STACK_WORDS    384u
#define LCD_TASK_PRIORITY         1u
#define LCD_MAILBOX_WAIT_MS      50u

/* 静态层：上电或切页时画一次 */
static void ui_repaint(void)
{
  LCD_FillRectUp(0u, 0u, LCD_WIDTH, LCD_HEIGHT, GUI_BG);

  /* 顶栏 */
  LCD_FillRectUp(0u, 218u, LCD_WIDTH, 22u, GUI_PANEL);
  LCD_DrawStringUp(6u, 221u, "DMM", GUI_TEXT, GUI_PANEL);

  /* 左侧绘制区：x 8~219，y 34~201 */
  LCD_DrawRectUp(8u, 34u, 212u, 168u, GUI_FRAME);

  /* x = 224 起是右侧按键列（x 228~314），这里只画一条分隔线 */
  LCD_DrawVLineUp(224u, 30u, 176u, GUI_FRAME);

  /* 底栏左侧的 DMM 标签 */
  Dmm_Repaint();

  /* 顶栏右侧的稳压电源读数 */
  Ps_Repaint();
}

void LcdTask(void *pvParameters)
{
  dmm_msg_t msg;
  uint32_t last_seq = 0u;

  (void)pvParameters;

  LCD_Init();
  LCD_Backlight(true);

  ui_repaint();

  for (;;)
  {
    /* 带超时的 peek：没有新数据也不会卡死 */
    if (Dmm_Peek(&msg, pdMS_TO_TICKS(LCD_MAILBOX_WAIT_MS)) == pdPASS)
    {
      if (msg.seq != last_seq)
      {
        last_seq = msg.seq;
        Dmm_Update(msg.value, msg.range_idx, msg.valid);
        Ps_Update(msg.ps_mv, msg.ps_valid);
      }
    }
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
