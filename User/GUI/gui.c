#include "GUI/gui.h"

static EventGroupHandle_t s_gui_evt = NULL;

void GUI_Init(void)
{
  /* 幂等：调度器启动前可能被多次调用，只创建一次 */
  if (s_gui_evt == NULL)
  {
    s_gui_evt = xEventGroupCreate();
  }
}

void GUI_SetDirty(gui_evt_t bits)
{
  if (s_gui_evt != NULL)
  {
    (void)xEventGroupSetBits(s_gui_evt, bits);
  }
}

#if (INCLUDE_xTimerPendFunctionCall == 1)
void GUI_SetDirtyFromISR(gui_evt_t bits, BaseType_t *pxHigherPriorityTaskWoken)
{
  if (s_gui_evt != NULL)
  {
    (void)xEventGroupSetBitsFromISR(s_gui_evt, bits, pxHigherPriorityTaskWoken);
  }
}
#endif

gui_evt_t GUI_WaitDirty(TickType_t timeout)
{
  if (s_gui_evt == NULL)
  {
    return 0u;
  }

  /* xClearOnExit = pdTRUE：返回时自动清掉已置的位，避免重复处理；
   * xWaitForAllBits = pdFALSE：任一位就绪即返回（一位或多位同时返回）。 */
  return xEventGroupWaitBits(s_gui_evt, GUI_EVT_ALL, pdTRUE, pdFALSE, timeout);
}
