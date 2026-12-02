#include <stdio.h>
#include <string.h>

#include "lcd.h"
#include "GUI/gui_common.h"
#include "GUI/gui_dmm.h"
#include "Dmm/dmm_task.h"

#define DMM_RANGE_COUNT   7u

/*
 * 布局：底栏右侧（y 4..28 的整条底栏右半段）。
 * 底栏在右侧面板列下方，不与 y 34 以上的面板区重叠。
 */
#define DMM_BOX_X        120u
#define DMM_BOX_Y          4u
#define DMM_BOX_W        196u
#define DMM_BOX_H         24u
#define DMM_PREFIX_X     126u
#define DMM_TEXT_Y         8u
#define DMM_PREFIX_W      68u
#define DMM_VALUE_X      196u
#define DMM_VALUE_W      116u
#define DMM_INNER_Y        5u
#define DMM_INNER_H       22u

static const char *const s_prefix[DMM_RANGE_COUNT] =
{
  "DMM-50V:",
  "DMM-10V:",
  "DMM-2V:",
  "DMM-1k:",
  "DMM-10k:",
  "DMM-100k:",
  "DMM-1M:",
};

static uint8_t s_drawn_range = 0xFFu;
static char s_last_value_str[16] = {0};   /* 上一次画到屏上的数值串，用于内容级去重 */

/*
 * value：电压档为微伏，电阻档为欧姆
 * 电压小于 1V 时改用 mV 显示（1 位小数，分辨率 0.1mV），避免出现 0.0152V 这类读法
 */
static void dmm_format(char *buf, size_t len, int32_t value, uint8_t range, uint8_t valid)
{
  uint32_t a;
  const char *sign = "";

  if (valid == 0u)
  {
    (void)snprintf(buf, len, "--.----");
    return;
  }

  a = (uint32_t)((value < 0) ? -value : value);
  if (value < 0)
  {
    sign = "-";
  }

  if (range <= 2u)   /* 电压档 */
  {
    if (a < 1000000u)
    {
      /* < 1V：mV，1 位小数 */
      (void)snprintf(buf, len, "%s%lu.%lumV", sign,
                     (unsigned long)(a / 1000u), (unsigned long)((a % 1000u) / 100u));
    }
    else
    {
      /* >= 1V：保持原档位的小数位（50V 2 位 / 10V 3 位 / 2V 4 位） */
      uint8_t dec = (range == 0u) ? 2u : ((range == 1u) ? 3u : 4u);
      uint32_t div = (dec == 2u) ? 10000u : ((dec == 3u) ? 1000u : 100u);

      (void)snprintf(buf, len, "%s%lu.%0*luV", sign,
                     (unsigned long)(a / 1000000u), (int)dec,
                     (unsigned long)((a % 1000000u) / div));
    }
    return;
  }

  /* 电阻档：单位 Ω，自适应 k/M；开路显示 OL */
  if (value == DMM_OHM_OVERFLOW)
  {
    (void)snprintf(buf, len, "OL");
    return;
  }

  if (a >= 1000000u)
  {
    (void)snprintf(buf, len, "%lu.%03luMR",
                   (unsigned long)(a / 1000000u), (unsigned long)((a % 1000000u) / 1000u));
  }
  else if (a >= 1000u)
  {
    (void)snprintf(buf, len, "%lu.%03lukR",
                   (unsigned long)(a / 1000u), (unsigned long)(a % 1000u));
  }
  else
  {
    (void)snprintf(buf, len, "%luR", (unsigned long)a);
  }
}

void Dmm_Repaint(void)
{
  LCD_FillRectUp(DMM_BOX_X, DMM_BOX_Y, DMM_BOX_W, DMM_BOX_H, GUI_PANEL);
  LCD_DrawRectUp(DMM_BOX_X, DMM_BOX_Y, DMM_BOX_W, DMM_BOX_H, GUI_FRAME);

  LCD_FillRectUp(DMM_VALUE_X, DMM_INNER_Y, DMM_VALUE_W, DMM_INNER_H, GUI_PANEL);
  LCD_DrawStringUp(DMM_VALUE_X, DMM_TEXT_Y, "--.----", GUI_TEXT, GUI_PANEL);

  s_drawn_range = 0xFFu;   /* 强制下一次更新重画前缀 */
  s_last_value_str[0] = '\0';   /* 强制下一次更新重画数值 */
}

void Dmm_Update(int32_t value, uint8_t range_idx, uint8_t valid)
{
  char buf[16];

  if (range_idx >= DMM_RANGE_COUNT)
  {
    range_idx = 0u;
  }

  /* 量程变了才重画前缀，正常刷新只动数值 */
  if (range_idx != s_drawn_range)
  {
    LCD_FillRectUp(DMM_PREFIX_X, DMM_INNER_Y, DMM_PREFIX_W, DMM_INNER_H, GUI_PANEL);
    LCD_DrawStringUp(DMM_PREFIX_X, DMM_TEXT_Y, s_prefix[range_idx], GUI_TEXT_DIM, GUI_PANEL);
    s_drawn_range = range_idx;
    s_last_value_str[0] = '\0';   /* 量程变了，单位/格式可能变，强制重画数值 */
  }

  dmm_format(buf, sizeof(buf), value, range_idx, valid);

  /* 内容级去重：显示串与上一帧逐位相同就跳过，不发 SPI */
  if (strcmp(buf, s_last_value_str) == 0)
  {
    return;
  }

  LCD_FillRectUp(DMM_VALUE_X, DMM_INNER_Y, DMM_VALUE_W, DMM_INNER_H, GUI_PANEL);
  LCD_DrawStringUp(DMM_VALUE_X, DMM_TEXT_Y, buf, GUI_TEXT, GUI_PANEL);
  (void)strcpy(s_last_value_str, buf);
}
