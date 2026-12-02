#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#include "main.h"
#include "buzzer_task.h"

#define BUZZER_TASK_STACK_WORDS    128u
#define BUZZER_TASK_PRIORITY       1u
#define BUZZER_ON_MS               100u

static SemaphoreHandle_t s_buzzer_sem = NULL;

static void buzzer_on(void)
{
  HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_SET);
}

static void buzzer_off(void)
{
  HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_RESET);
}

void Buzzer_Notify(void)
{
  if (s_buzzer_sem != NULL)
  {
    (void)xSemaphoreGive(s_buzzer_sem);
  }
}

void BuzzerTask(void *pvParameters)
{
  (void)pvParameters;

  buzzer_off();

  for (;;)
  {
    if (xSemaphoreTake(s_buzzer_sem, portMAX_DELAY) == pdTRUE)
    {
      buzzer_on();
      vTaskDelay(pdMS_TO_TICKS(BUZZER_ON_MS));
      buzzer_off();
    }
  }
}

void BuzzerTask_Start(void)
{
  s_buzzer_sem = xSemaphoreCreateBinary();
  if (s_buzzer_sem == NULL)
  {
    Error_Handler();
  }

  if (xTaskCreate(BuzzerTask, "BuzzerTask", BUZZER_TASK_STACK_WORDS, NULL,
                  BUZZER_TASK_PRIORITY, NULL) != pdPASS)
  {
    Error_Handler();
  }
}
