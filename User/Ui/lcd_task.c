#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "lcd.h"
#include "lcd_task.h"
#include "lvgl.h"
#include "Ui/lvgl_port.h"
#include "GUI/gui.h"
#include "GUI/gui_ctrl.h"
#include "GUI/gui_dmm.h"
#include "GUI/gui_ps.h"
#include "GUI/gui_scope.h"
#include "Dmm/dmm_task.h"
#include "Scope/scope_acq.h"
#include "Scope/scope_task.h"
#include "Awg/awg.h"

#define LCD_TASK_STACK_WORDS    1024u
#define LCD_TASK_PRIORITY         1u
#define LCD_REFRESH_MS           20u
#define LCD_HEARTBEAT_MS       1000u

static void ui_repaint(void)
{
  GuiScope_Repaint();
}

void LcdTask(void *pvParameters)
{
  dmm_msg_t msg;
  gui_evt_t bits;
  TickType_t last_heartbeat;

  (void)pvParameters;

  LCD_Init();
  LCD_Backlight(true);
  LvglPort_Init();
  ui_repaint();
  last_heartbeat = xTaskGetTickCount();

  for (;;)
  {
    /* 原事件与页面逻辑不变，LVGL 只在 LcdTask 中执行 */
    bits = GUI_WaitDirty(pdMS_TO_TICKS(LCD_REFRESH_MS));

    if ((bits & GUI_EVT_REPAINT) != 0u)
    {
      ui_repaint();
    }

    if ((bits & GUI_EVT_KEY) != 0u)
    {
      GuiScope_Update(GuiCtrl_ProcessKeys());
    }

    if ((bits & GUI_EVT_WAVE) != 0u)
    {
      GuiScope_DrawWave();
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

    /* 保留原秒级兜底刷新；内容去重会跳过未变化的读数 */
    if ((xTaskGetTickCount() - last_heartbeat) >= pdMS_TO_TICKS(LCD_HEARTBEAT_MS))
    {
      if (Dmm_Peek(&msg, 0u) == pdPASS)
      {
        Dmm_Update(msg.value, msg.range_idx, msg.valid);
        Ps_Update(msg.ps_mv, msg.ps_valid);
      }
      last_heartbeat = xTaskGetTickCount();
    }

    (void)lv_timer_handler();
  }
}

void LcdTask_Start(void)
{
  GUI_Init();       /* 创建事件组，须在调度器启动前完成 */
  GuiCtrl_Init();   /* 创建按键队列并置默认 UI 状态 */

  ScopeAcq_Init();  /* ADC1 规则组 + TIM3 时基，DMM 校准已在 DmmAcq_Start 完成 */
  Awg_Init();       /* DAC + TIM5 + DMA，默认关闭 */

  /* 按当前 GUI 档位启动采集（默认 Auto 模式） */
  ScopeAcq_SetTimebase(GuiCtrl_TimeDivUs());
  ScopeAcq_SetAuto(1u);
  ScopeAcq_Start();

  if (xTaskCreate(LcdTask, "LcdTask", LCD_TASK_STACK_WORDS, NULL,
                  LCD_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }

  ScopeTask_Start();
}
