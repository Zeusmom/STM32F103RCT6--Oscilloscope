#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "lcd.h"
#include "lcd_task.h"
#include "GUI/gui.h"
#include "GUI/gui_ctrl.h"
#include "GUI/gui_dmm.h"
#include "GUI/gui_ps.h"
#include "GUI/gui_scope.h"
#include "dmm_task.h"

#define LCD_TASK_STACK_WORDS    384u
#define LCD_TASK_PRIORITY         1u
#define LCD_HEARTBEAT_MS       1000u   /* 无脏位时的兜底节拍：抗偶发像素扰动，
                                          稳态下因 widget 内容去重不会产生 SPI 传输 */

/* 静态层：上电或切页时画一次（整页布局在 gui_scope.c） */
static void ui_repaint(void)
{
  GuiScope_Repaint();
}

void LcdTask(void *pvParameters)
{
  dmm_msg_t msg;
  gui_evt_t bits;

  (void)pvParameters;

  LCD_Init();
  LCD_Backlight(true);

  ui_repaint();

  for (;;)
  {
    /* 阻塞等待脏位：只有生产者置脏时才被唤醒（调度级按需） */
    bits = GUI_WaitDirty(pdMS_TO_TICKS(LCD_HEARTBEAT_MS));

    if (bits == 0u)
    {
      /* 心跳超时：取最新值重推一次，widget 内容去重会跳过未变化的部分 */
      if (Dmm_Peek(&msg, 0u) == pdPASS)
      {
        Dmm_Update(msg.value, msg.range_idx, msg.valid);
        Ps_Update(msg.ps_mv, msg.ps_valid);
      }
      continue;
    }

    if ((bits & GUI_EVT_REPAINT) != 0u)
    {
      ui_repaint();
    }

    if ((bits & GUI_EVT_KEY) != 0u)
    {
      GuiScope_Update(GuiCtrl_ProcessKeys());
    }

    if ((bits & GUI_EVT_DMM) != 0u)
    {
      if (Dmm_Peek(&msg, 0u) == pdPASS)
      {
        Dmm_Update(msg.value, msg.range_idx, msg.valid);
      }
    }

    if ((bits & GUI_EVT_PS) != 0u)
    {
      if (Dmm_Peek(&msg, 0u) == pdPASS)
      {
        Ps_Update(msg.ps_mv, msg.ps_valid);
      }
    }

    /* 后续扩展位在此分派：
     * if ((bits & GUI_EVT_WAVE) != 0u) { Scope_Update(); }
     * if ((bits & GUI_EVT_MENU) != 0u) { Menu_Update(); }
     */
  }
}

void LcdTask_Start(void)
{
  GUI_Init();       /* 创建事件组，须在调度器启动前完成 */
  GuiCtrl_Init();   /* 创建按键队列并置默认 UI 状态 */

  if (xTaskCreate(LcdTask, "LcdTask", LCD_TASK_STACK_WORDS, NULL,
                  LCD_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }
}
