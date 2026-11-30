#include <stdio.h>

#include "lcd.h"
#include "GUI/gui_common.h"
#include "GUI/gui_dmm.h"

#define DMM_RANGE_COUNT   7u

/*
 * 布局：放在底栏左侧。
 * 右侧 x 228~314 整列留给示波器操作按键，DMM 不占用按键区。
 */
#define DMM_BOX_X          6u
#define DMM_BOX_Y          2u
#define DMM_BOX_W        216u
#define DMM_BOX_H         26u
#define DMM_PREFIX_X      12u
#define DMM_TEXT_Y         9u
#define DMM_PREFIX_W     104u
#define DMM_VALUE_X      116u
#define DMM_VALUE_W      104u
#define DMM_INNER_Y        3u
#define DMM_INNER_H       24u

static const char *const s_prefix[DMM_RANGE_COUNT] =
{
  "DMM-50V:",
  "DMM-10V:",
  "DMM -- 2V:",
  "DMM -- 1k:",
  "DMM-10k:",
  "DMM100k:",
  "DMM -- 1M:",
};

static uint8_t s_drawn_range = 0xFFu;

/* value：电压档为微伏，电阻档为欧姆 */
static void dmm_format(char *buf, size_t len, int32_t value, uint8_t range, uint8_t valid)
{
  int32_t a;
  const char *sign = "";

  if (valid == 0u)
  {
    (void)snprintf(buf, len, "--.----");
    return;
  }

  a = (value < 0) ? -value : value;
  if (value < 0)
  {
    sign = "-";
  }

  switch (range)
  {
    case 0u:   /* 50V 档，2 位小数 */
      (void)snprintf(buf, len, "%s%ld.%02ldV", sign,
                     (long)(a / 1000000), (long)((a % 1000000) / 10000));
      break;

    case 1u:   /* 10V 档，3 位小数 */
      (void)snprintf(buf, len, "%s%ld.%03ldV", sign,
                     (long)(a / 1000000), (long)((a % 1000000) / 1000));
      break;

    case 2u:   /* 2V 档，4 位小数 */
      (void)snprintf(buf, len, "%s%ld.%04ldV", sign,
                     (long)(a / 1000000), (long)((a % 1000000) / 100));
      break;

    default:   /* 电阻档，单位 Ω，自适应 k/M */
      if (a >= 1000000)
      {
        (void)snprintf(buf, len, "%lu.%03luMR",
                       (unsigned long)(a / 1000000), (unsigned long)((a % 1000000) / 1000));
      }
      else if (a >= 1000)
      {
        (void)snprintf(buf, len, "%lu.%03lukR",
                       (unsigned long)(a / 1000), (unsigned long)(a % 1000));
      }
      else
      {
        (void)snprintf(buf, len, "%luR", (unsigned long)a);
      }
      break;
  }
}

void Dmm_Repaint(void)
{
  LCD_FillRectUp(DMM_BOX_X, DMM_BOX_Y, DMM_BOX_W, DMM_BOX_H, GUI_PANEL);
  LCD_DrawRectUp(DMM_BOX_X, DMM_BOX_Y, DMM_BOX_W, DMM_BOX_H, GUI_FRAME);

  LCD_FillRectUp(DMM_VALUE_X, DMM_INNER_Y, DMM_VALUE_W, DMM_INNER_H, GUI_PANEL);
  LCD_DrawStringUp(DMM_VALUE_X, DMM_TEXT_Y, "--.----", GUI_TEXT, GUI_PANEL);

  s_drawn_range = 0xFFu;   /* 强制下一次更新重画前缀 */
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
  }

  dmm_format(buf, sizeof(buf), value, range_idx, valid);

  LCD_FillRectUp(DMM_VALUE_X, DMM_INNER_Y, DMM_VALUE_W, DMM_INNER_H, GUI_PANEL);
  LCD_DrawStringUp(DMM_VALUE_X, DMM_TEXT_Y, buf, GUI_TEXT, GUI_PANEL);
}
