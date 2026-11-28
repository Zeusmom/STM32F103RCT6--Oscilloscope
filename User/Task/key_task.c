#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "key.h"
#include "key_task.h"
#include "buzzer_task.h"

#define KEY_TASK_STACK_WORDS    256u
#define KEY_TASK_PRIORITY       2u

/* 按键松开时触发，通知蜂鸣器任务鸣叫一次 */
void Key_PressedCallback(key_id_t key)
{
  (void)key;

  Buzzer_Notify();
}

void KeyTask(void *pvParameters)
{
  TickType_t last_wake;

  (void)pvParameters;

  Key_Init();
  last_wake = xTaskGetTickCount();

  for (;;)
  {
    Key_Scan();
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(KEY_SCAN_PERIOD_MS));
  }
}

void KeyTask_Start(void)
{
  if (xTaskCreate(KeyTask, "KeyTask", KEY_TASK_STACK_WORDS, NULL,
                  KEY_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }
}
