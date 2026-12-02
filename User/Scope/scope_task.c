/*
 * scope_task.c
 *
 * 轻量节拍任务（10ms）：
 *   1. 调 ScopeAcq_Poll() 处理完成帧、重新布防、Auto 模式强制触发；
 *   2. 有新帧就给 LcdTask 置 GUI_EVT_WAVE 脏位；
 *   3. Single 模式采到一帧后停止采集，实现“冻结波形”。
 */

#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "scope_task.h"
#include "Scope/scope_acq.h"
#include "GUI/gui.h"
#include "GUI/gui_ctrl.h"

#define SCOPE_TASK_STACK_WORDS    192u
#define SCOPE_TASK_PRIORITY         2u
#define SCOPE_TASK_PERIOD_MS       10u

static void ScopeTask(void *pvParameters)
{
  (void)pvParameters;

  for (;;)
  {
    const gui_state_t *st = GuiCtrl_State();

    if (ScopeAcq_Poll() != 0u)
    {
      GUI_SetDirty(GUI_EVT_WAVE);

      if ((st->run_mode == (uint8_t)GUI_RUN_SINGLE) && (ScopeAcq_IsRunning() != 0u))
      {
        ScopeAcq_Stop();       /* 单次触发：冻结当前帧 */
      }
    }

    vTaskDelay(pdMS_TO_TICKS(SCOPE_TASK_PERIOD_MS));
  }
}

void ScopeTask_Start(void)
{
  if (xTaskCreate(ScopeTask, "ScopeTask", SCOPE_TASK_STACK_WORDS, NULL,
                  SCOPE_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }
}
