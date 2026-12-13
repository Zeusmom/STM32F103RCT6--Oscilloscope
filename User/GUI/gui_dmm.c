#include <stdio.h>
#include <string.h>

#include "GUI/gui_common.h"
#include "GUI/gui_dmm.h"
#include "Dmm/dmm_task.h"

#define DMM_RANGE_COUNT   7u

static const char *const s_prefix[DMM_RANGE_COUNT] =
{
  "DMM-50V:", "DMM-10V:", "DMM-2V:", "DMM-1k:",
  "DMM-10k:", "DMM-100k:", "DMM-1M:",
};

static lv_obj_t *s_box;
static lv_obj_t *s_prefix_label;
static lv_obj_t *s_value_label;
static lv_style_t s_panel_style;
static lv_style_t s_text_style;
static lv_style_t s_dim_style;

static uint8_t s_drawn_range = 0xFFu;
static char s_last_value_str[16] = {0};

/* value：电压档为微伏，电阻档为欧姆；格式规则保持不变 */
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

  if (range <= 2u)
  {
    if (a < 1000000u)
    {
      (void)snprintf(buf, len, "%s%lu.%lumV", sign,
                     (unsigned long)(a / 1000u), (unsigned long)((a % 1000u) / 100u));
    }
    else
    {
      uint8_t dec = (range == 0u) ? 2u : ((range == 1u) ? 3u : 4u);
      uint32_t div = (dec == 2u) ? 10000u : ((dec == 3u) ? 1000u : 100u);

      (void)snprintf(buf, len, "%s%lu.%0*luV", sign,
                     (unsigned long)(a / 1000000u), (int)dec,
                     (unsigned long)((a % 1000000u) / div));
    }
    return;
  }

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

static void dmm_create(void)
{
  lv_style_init(&s_panel_style);
  lv_style_set_bg_color(&s_panel_style, GUI_PANEL);
  lv_style_set_bg_opa(&s_panel_style, LV_OPA_COVER);
  lv_style_set_border_color(&s_panel_style, GUI_FRAME);
  lv_style_set_border_width(&s_panel_style, 1);
  lv_style_set_pad_all(&s_panel_style, 0);

  lv_style_init(&s_text_style);
  lv_style_set_text_color(&s_text_style, GUI_TEXT);
  lv_style_init(&s_dim_style);
  lv_style_set_text_color(&s_dim_style, GUI_TEXT_DIM);

  /* 原 Up 布局 (120,4,196,24) 转为 LVGL 顶左坐标 (120,212) */
  s_box = lv_obj_create(lv_scr_act());
  lv_obj_set_pos(s_box, 120, 212);
  lv_obj_set_size(s_box, 196, 24);
  lv_obj_clear_flag(s_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_style(s_box, &s_panel_style, 0);

  s_prefix_label = lv_label_create(s_box);
  lv_obj_add_style(s_prefix_label, &s_dim_style, 0);
  lv_obj_set_pos(s_prefix_label, 6, 4);
  lv_obj_set_size(s_prefix_label, 80, 16);
  lv_label_set_long_mode(s_prefix_label, LV_LABEL_LONG_CLIP);

  s_value_label = lv_label_create(s_box);
  lv_obj_add_style(s_value_label, &s_text_style, 0);
  /* 为最长的 DMM-100k: 前缀预留 80px，并与读数保持 4px 间隔 */
  lv_obj_set_pos(s_value_label, 90, 4);
  lv_obj_set_size(s_value_label, 102, 16);
  lv_label_set_long_mode(s_value_label, LV_LABEL_LONG_CLIP);
}

void Dmm_Repaint(void)
{
  if (s_box == NULL)
  {
    dmm_create();
  }

  lv_label_set_text(s_value_label, "--.----");
  s_drawn_range = 0xFFu;
  s_last_value_str[0] = '\0';
}

void Dmm_Update(int32_t value, uint8_t range_idx, uint8_t valid)
{
  char buf[16];

  if (s_box == NULL)
  {
    Dmm_Repaint();
  }
  if (range_idx >= DMM_RANGE_COUNT)
  {
    range_idx = 0u;
  }

  if (range_idx != s_drawn_range)
  {
    lv_label_set_text(s_prefix_label, s_prefix[range_idx]);
    s_drawn_range = range_idx;
    s_last_value_str[0] = '\0';
  }

  dmm_format(buf, sizeof(buf), value, range_idx, valid);
  if (strcmp(buf, s_last_value_str) == 0)
  {
    return;
  }

  lv_label_set_text(s_value_label, buf);
  (void)strcpy(s_last_value_str, buf);
}
