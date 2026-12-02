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
#include "Dmm/dmm_task.h"
#include "Scope/scope_acq.h"
#include "Scope/scope_task.h"
#include "Awg/awg.h"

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

    if ((bits & GUI_EVT_WAVE) != 0u)
    {
      GuiScope_DrawWave();   /* Vpp/触发状态已在行缓冲内叠加 */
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
     * if ((bits & GUI_EVT_PAGE) != 0u) { GuiPages_Switch(); }
     */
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
