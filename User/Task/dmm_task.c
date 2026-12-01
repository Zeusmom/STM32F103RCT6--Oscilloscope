#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

#include "main.h"
#include "dmm_task.h"
#include "GUI/gui.h"

/* 邮箱：长度为 1 的队列，xQueueOverwrite 保证永远只保留最新一条 */
static QueueHandle_t s_mailbox = NULL;
static uint32_t s_seq = 0u;

void DmmTask_Start(void)
{
  if (s_mailbox == NULL)
  {
    s_mailbox = xQueueCreate(1u, sizeof(dmm_msg_t));
    if (s_mailbox == NULL)
    {
      Error_Handler();
    }
  }
}

BaseType_t Dmm_Post(const dmm_msg_t *msg)
{
  dmm_msg_t m;

  if ((s_mailbox == NULL) || (msg == NULL))
  {
    return pdFAIL;
  }

  BaseType_t ret;

  m = *msg;
  m.seq = ++s_seq;
  ret = xQueueOverwrite(s_mailbox, &m);

  /* 数据就绪即置脏，唤醒 LcdTask 按需重绘（DMM 与 Pwr 同组采样，一起刷新） */
  if (ret == pdPASS)
  {
    GUI_SetDirty(GUI_EVT_DMM | GUI_EVT_PS);
  }

  return ret;
}

BaseType_t Dmm_Peek(dmm_msg_t *out, TickType_t timeout)
{
  if ((s_mailbox == NULL) || (out == NULL))
  {
    return pdFAIL;
  }

  return xQueuePeek(s_mailbox, out, timeout);
}
