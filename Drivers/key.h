/*
 * key.h
 *
 *  Created on: 2026年11月27日
 *      Author: syizh
 */

#ifndef KEY_H_
#define KEY_H_

#include <stdint.h>

/* 扫描周期与消抖时间，消抖次数 = KEY_DEBOUNCE_MS / KEY_SCAN_PERIOD_MS */
#define KEY_SCAN_PERIOD_MS    10u
#define KEY_DEBOUNCE_MS       20u

typedef enum
{
  KEY_ID_KEY1 = 1,
  KEY_ID_KEY2,
  KEY_ID_KEY3,
  KEY_ID_KEY4,
  KEY_ID_UP,
  KEY_ID_DOWN,
  KEY_ID_COUNT
} key_id_t;

void Key_Init(void);

/* 每 KEY_SCAN_PERIOD_MS 调用一次 */
void Key_Scan(void);

/* 松开（上升沿）时回调，由任务层实现 */
void Key_PressedCallback(key_id_t key);

#endif /* KEY_H_ */
