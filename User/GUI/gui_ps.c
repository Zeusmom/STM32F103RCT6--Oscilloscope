/* 稳压电源输出电压显示，采样和换算仍由 dmm_acq.c 完成 */
#include <stdio.h>

#include "GUI/gui_common.h"
#include "GUI/gui_ps.h"

static lv_obj_t *s_box;
static lv_obj_t *s_value_label;
static lv_style_t s_panel_style;
static lv_style_t s_text_style;
static lv_style_t s_dim_style;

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

static void ps_create(void)
{
  lv_obj_t *label;

  lv_style_init(&s_panel_style);
  lv_style_set_bg_color(&s_panel_style, GUI_PANEL);
  lv_style_set_bg_opa(&s_panel_style, LV_OPA_COVER);
  lv_style_set_border_width(&s_panel_style, 0);
  lv_style_set_pad_all(&s_panel_style, 0);

  lv_style_init(&s_text_style);
  lv_style_set_text_color(&s_text_style, GUI_TEXT);
  lv_style_init(&s_dim_style);
  lv_style_set_text_color(&s_dim_style, GUI_TEXT_DIM);

  /* 原 Up 布局 (4,4,112,24) 转为 LVGL 顶左坐标 (4,212) */
  s_box = lv_obj_create(lv_scr_act());
  lv_obj_set_pos(s_box, 4, 212);
  lv_obj_set_size(s_box, 112, 24);
  lv_obj_clear_flag(s_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_style(s_box, &s_panel_style, 0);

  label = lv_label_create(s_box);
  lv_obj_add_style(label, &s_dim_style, 0);
  lv_obj_set_pos(label, 6, 4);
  lv_label_set_text(label, "Pwr:");

  s_value_label = lv_label_create(s_box);
  lv_obj_add_style(s_value_label, &s_text_style, 0);
  lv_obj_set_pos(s_value_label, 42, 4);
  lv_obj_set_size(s_value_label, 66, 16);
  lv_label_set_long_mode(s_value_label, LV_LABEL_LONG_CLIP);
}

void Ps_Repaint(void)
{
  if (s_box == NULL)
  {
    ps_create();
  }

  lv_label_set_text(s_value_label, "--.---V");
  s_last_valid = 0xFFu;
}

void Ps_Update(int32_t mv, uint8_t valid)
{
  char buf[16];

  if (s_box == NULL)
  {
    Ps_Repaint();
  }
  if ((valid == s_last_valid) && (mv == s_last_mv))
  {
    return;
  }

  ps_format(buf, sizeof(buf), mv, valid);
  lv_label_set_text(s_value_label, buf);
  s_last_mv = mv;
  s_last_valid = valid;
}
