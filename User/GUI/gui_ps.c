/*
 * 稳压电源（Boost，实测 3.24V~17.40V 可调）输出电压显示
 * 顶栏右侧显示 "Pwr: xx.xxxV"
 *
 * 采样链路：输出轨 → R66(100k)+R67(20k) → R69(10k) 到 GND，分压比 1/13
 *          → TLV9062 跟随器 → PB0 (ADC1_IN8)
 * 换算：与 VREFINT 同组采样，用比值法 Vout = raw_ps/raw_ref × VREFINT × 13，
 *       由 dmm_acq.c 完成后经邮箱送到这里，因此不受 3.3V 轨波动影响。
 */
#include <stdio.h>

#include "lcd.h"
#include "GUI/gui_common.h"
#include "GUI/gui_ps.h"

/* 底栏左侧（与 DMM 标签同一行，y 4..28） */
#define PS_PANEL_X       4u
#define PS_PANEL_Y       4u
#define PS_PANEL_W     112u
#define PS_PANEL_H      24u

#define PS_PREFIX_X     10u
#define PS_TEXT_Y        8u    /* 字符格底边，占 8~23 */

#define PS_VALUE_X      46u
#define PS_VALUE_W      66u

static int32_t s_last_mv;
static uint8_t s_last_valid = 0xFFu;

static void ps_format(char *buf, size_t len, int32_t mv, uint8_t valid)
{
  if (valid == 0u)
  {
    (void)snprintf(buf, len, "--.---V");
    return;
  }

  if (mv < 0)
  {
    mv = 0;
  }

  (void)snprintf(buf, len, "%ld.%03ldV",
                 (long)(mv / 1000), (long)(mv % 1000));
}

void Ps_Repaint(void)
{
  LCD_FillRectUp(PS_PANEL_X, PS_PANEL_Y, PS_PANEL_W, PS_PANEL_H, GUI_PANEL);
  LCD_DrawStringUp(PS_PREFIX_X, PS_TEXT_Y, "Pwr:", GUI_TEXT_DIM, GUI_PANEL);
  LCD_FillRectUp(PS_VALUE_X, PS_PANEL_Y, PS_VALUE_W, PS_PANEL_H, GUI_PANEL);
  LCD_DrawStringUp(PS_VALUE_X, PS_TEXT_Y, "--.---V", GUI_TEXT, GUI_PANEL);

  s_last_valid = 0xFFu;
}

void Ps_Update(int32_t mv, uint8_t valid)
{
  char buf[16];

  if ((valid == s_last_valid) && (mv == s_last_mv))
  {
    return;
  }

  ps_format(buf, sizeof(buf), mv, valid);

  LCD_FillRectUp(PS_VALUE_X, PS_PANEL_Y, PS_VALUE_W, PS_PANEL_H, GUI_PANEL);
  LCD_DrawStringUp(PS_VALUE_X, PS_TEXT_Y, buf, GUI_TEXT, GUI_PANEL);

  s_last_mv = mv;
  s_last_valid = valid;
}
