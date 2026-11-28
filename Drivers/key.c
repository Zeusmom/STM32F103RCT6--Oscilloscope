/*
 * key.c
 *
 *  Created on: 2026年11月27日
 *      Author: syizh
 */

#include "key.h"
#include "main.h"

#define KEY_NUM    ((uint32_t)(KEY_ID_COUNT - KEY_ID_KEY1))

typedef struct
{
  GPIO_TypeDef *port;
  uint16_t      pin;
} key_hw_t;

/* 六个按键均为上拉输入，按下为低电平 */
static const key_hw_t s_keys[KEY_NUM] =
{
  { KEY1_GPIO_Port,     KEY1_Pin     },
  { KEY2_GPIO_Port,     KEY2_Pin     },
  { KEY3_GPIO_Port,     KEY3_Pin     },
  { KEY4_GPIO_Port,     KEY4_Pin     },
  { KEY_UP_GPIO_Port,   KEY_UP_Pin   },
  { KEY_DOWN_GPIO_Port, KEY_DOWN_Pin },
};

/* 1 = 松开，0 = 按下 */
static uint8_t s_stable[KEY_NUM];
static uint8_t s_filter[KEY_NUM];

static uint8_t key_read_raw(const key_hw_t *key, uint32_t idr_a, uint32_t idr_c)
{
  uint32_t idr = (key->port == GPIOA) ? idr_a : idr_c;

  return ((idr & key->pin) != 0u) ? 1u : 0u;
}

void Key_Init(void)
{
  uint32_t idr_a = GPIOA->IDR;
  uint32_t idr_c = GPIOC->IDR;
  uint32_t i;

  for (i = 0u; i < KEY_NUM; i++)
  {
    s_stable[i] = key_read_raw(&s_keys[i], idr_a, idr_c);
    s_filter[i] = 0u;
  }
}

void Key_Scan(void)
{
  uint32_t idr_a = GPIOA->IDR;
  uint32_t idr_c = GPIOC->IDR;
  uint32_t i;

  for (i = 0u; i < KEY_NUM; i++)
  {
    uint8_t raw = key_read_raw(&s_keys[i], idr_a, idr_c);

    if (raw == s_stable[i])
    {
      s_filter[i] = 0u;
      continue;
    }

    s_filter[i]++;
    if (s_filter[i] < (KEY_DEBOUNCE_MS / KEY_SCAN_PERIOD_MS))
    {
      continue;
    }

    s_filter[i] = 0u;
    s_stable[i] = raw;

    /* 只在松开（上升沿）时产生一次有效按键 */
    if (raw != 0u)
    {
      Key_PressedCallback((key_id_t)(KEY_ID_KEY1 + i));
    }
  }
}

/* 默认空实现，任务层定义同名函数即可覆盖 */
__weak void Key_PressedCallback(key_id_t key)
{
  (void)key;
}
