/*
 * 原示波器单页面的 LVGL 渲染实现。
 * 状态、采样换算和按键功能仍由 gui_ctrl/scope_acq 提供，本文件只负责显示。
 */
#include <stdio.h>
#include <string.h>

#include "GUI/gui_common.h"
#include "GUI/gui_ctrl.h"
#include "GUI/gui_dmm.h"
#include "GUI/gui_ps.h"
#include "GUI/gui_scope.h"
#include "Scope/scope_acq.h"

#define SC_WAVE_X       8u
#define SC_WAVE_Y      38u
#define SC_WAVE_W      GUI_WAVE_W
#define SC_WAVE_H      GUI_WAVE_H
#define SC_GRID_STEP   24u

#define SC_LABEL_X      8u
#define SC_LABEL_W    164u
#define SC_ROW1_Y     222u
#define SC_ROW2_Y     204u
#define SC_DELTA_Y    186u
#define SC_ZOOM_X     174u
#define SC_ZOOM_W      50u

#define SC_PANEL_X    228u
#define SC_PANEL_W     88u
#define SC_TITLE_H     16u
#define SC_BUTTON_CNT   9u

#define SC_CUR_COLOR0  GUI_ACCENT
#define SC_CUR_COLOR1  GUI_WARN
#define SC_TRACE_COLOR GUI_OK

#define SC_UP_TO_LV(y, h)  (LCD_HEIGHT - (y) - (h))

typedef struct
{
  lv_obj_t *box;
  lv_obj_t *label;
} scope_button_t;

static lv_obj_t *s_root;
static lv_obj_t *s_wave;
static lv_obj_t *s_meas_label;
static lv_obj_t *s_cursor_label[2];
static lv_obj_t *s_delta_label;
static lv_obj_t *s_zoom_label[2];
static scope_button_t s_buttons[SC_BUTTON_CNT];

static lv_style_t s_style_panel;
static lv_style_t s_style_header;
static lv_style_t s_style_button;
static lv_style_t s_style_button_focused;
static lv_style_t s_style_text;
static lv_style_t s_style_cursor0;
static lv_style_t s_style_cursor1;
static lv_style_t s_style_zoom;

static uint8_t s_drawn_x[2];
static uint8_t s_drawn_y[2];
static uint8_t s_drawn_focus = 0xFFu;
static uint8_t s_drawn_mode = 0xFFu;
static uint8_t s_drawn_wave = 0xFFu;
static uint8_t s_drawn_freq = 0xFFu;

static scope_frame_t s_frame;
static int16_t s_row_lo[SCOPE_COL_NUM];
static int16_t s_row_hi[SCOPE_COL_NUM];
static uint16_t s_last_row_chk;
static uint8_t s_wave_valid;
static char s_meas[20];

/* ---- 原有数值格式化与游标换算 ---- */

static void fmt_time_us(uint32_t us, char *b, size_t n)
{
  if (us < 1000u)
  {
    snprintf(b, n, "%luus", (unsigned long)us);
  }
  else if (us < 10000u)
  {
    snprintf(b, n, "%lu.%02lums", (unsigned long)(us / 1000u),
             (unsigned long)((us % 1000u) / 10u));
  }
  else if (us < 100000u)
  {
    snprintf(b, n, "%lu.%01lums", (unsigned long)(us / 1000u),
             (unsigned long)((us % 1000u) / 100u));
  }
  else if (us < 1000000u)
  {
    snprintf(b, n, "%lums", (unsigned long)(us / 1000u));
  }
  else if (us < 10000000u)
  {
    snprintf(b, n, "%lu.%02lus", (unsigned long)(us / 1000000u),
             (unsigned long)((us % 1000000u) / 10000u));
  }
  else
  {
    snprintf(b, n, "%lus", (unsigned long)(us / 1000000u));
  }
}

static void fmt_volt_mv(int32_t mv, char *b, size_t n)
{
  const char *sign = (mv < 0) ? "-" : "";
  uint32_t a = (uint32_t)((mv < 0) ? -(int64_t)mv : (int64_t)mv);

  if (a < 1000u)
  {
    snprintf(b, n, "%s%lumV", sign, (unsigned long)a);
  }
  else if (a < 10000u)
  {
    snprintf(b, n, "%s%lu.%02luV", sign, (unsigned long)(a / 1000u),
             (unsigned long)((a % 1000u) / 10u));
  }
  else
  {
    snprintf(b, n, "%s%lu.%01luV", sign, (unsigned long)(a / 1000u),
             (unsigned long)((a % 1000u) / 100u));
  }
}

static void fmt_freq_hz(uint32_t hz, char *b, size_t n)
{
  if (hz < 1000u)
  {
    snprintf(b, n, "%luHz", (unsigned long)hz);
  }
  else if (hz < 10000u)
  {
    snprintf(b, n, "%lu.%03lukHz", (unsigned long)(hz / 1000u),
             (unsigned long)(hz % 1000u));
  }
  else
  {
    snprintf(b, n, "%lu.%02lukHz", (unsigned long)(hz / 1000u),
             (unsigned long)((hz % 1000u) / 10u));
  }
}

static uint32_t time_at(uint8_t x_px)
{
  return (uint32_t)(((uint32_t)x_px * GuiCtrl_TimeDivUs()) / SC_GRID_STEP);
}

static int32_t volt_at(uint8_t y_px)
{
  int32_t v = ((int32_t)y_px - (int32_t)(SC_WAVE_H / 2u)) * (int32_t)GuiCtrl_VoltDivMv();
  return v / (int32_t)SC_GRID_STEP;
}

/* ADC 码值 -> 画布相对行（0 底边，143 顶边），公式保持不变 */
static int16_t code_to_row(uint16_t code)
{
  int32_t vdda = (int32_t)ScopeAcq_VddaMv();
  int32_t volt = (int32_t)GuiCtrl_VoltDivMv();
  int32_t mv;
  int32_t row;

  if (volt < 1)
  {
    volt = 1;
  }

  mv = (2 * (int32_t)code * vdda) / 4095 - 2500;
  row = (int32_t)(GUI_WAVE_H / 2u) + (mv * (int32_t)(GUI_WAVE_H / 6u)) / volt;

  if (row < 0)
  {
    row = 0;
  }
  if (row > (int32_t)(GUI_WAVE_H - 1u))
  {
    row = (int32_t)(GUI_WAVE_H - 1u);
  }
  return (int16_t)row;
}

/* 重新生成 216 列 min/max，并用帧级校验跳过内容相同的重绘 */
static uint8_t wave_rebuild(void)
{
  uint8_t was_valid = s_wave_valid;
  uint16_t row_chk = 0u;
  uint16_t x;

  if (s_frame.valid == 0u)
  {
    s_wave_valid = 0u;
    return was_valid;
  }

  for (x = 0u; x < GUI_WAVE_W; x++)
  {
    int16_t lo = code_to_row(s_frame.ymin[x]);
    int16_t hi = code_to_row(s_frame.ymax[x]);

    if (lo > hi)
    {
      int16_t t = lo;
      lo = hi;
      hi = t;
    }
    s_row_lo[x] = lo;
    s_row_hi[x] = hi;
  }

  /* 相邻列补竖线，保持方波边沿和陡峭斜率连续 */
  for (x = 1u; x < GUI_WAVE_W; x++)
  {
    if (s_row_lo[x] > s_row_hi[x - 1u])
    {
      s_row_lo[x] = s_row_hi[x - 1u];
    }
    if (s_row_hi[x] < s_row_lo[x - 1u])
    {
      s_row_hi[x] = s_row_lo[x - 1u];
    }
    row_chk = (uint16_t)(row_chk ^ (uint16_t)(s_row_lo[x] + s_row_hi[x]));
  }
  row_chk = (uint16_t)(row_chk ^ (uint16_t)(s_row_lo[0] + s_row_hi[0]));

  s_wave_valid = 1u;
  if ((was_valid != 0u) && (row_chk == s_last_row_chk))
  {
    return 0u;
  }

  s_last_row_chk = row_chk;
  return 1u;
}

static void scope_measure_text(void)
{
  char vb[10];
  char buf[16];
  int32_t vpp_mv;

  if (s_frame.valid == 0u)
  {
    (void)snprintf(buf, sizeof(buf), "WAIT");
  }
  else
  {
    vpp_mv = (2 * (int32_t)s_frame.vpp_code * (int32_t)ScopeAcq_VddaMv()) / 4095;
    fmt_volt_mv(vpp_mv, vb, sizeof(vb));
    (void)snprintf(buf, sizeof(buf), "Vpp:%s", vb);
  }

  (void)snprintf(s_meas, sizeof(s_meas), "%c %s",
                 ((s_frame.valid != 0u) && (s_frame.triggered != 0u)) ? 'T' : 'A', buf);
}

static void draw_fill(lv_draw_ctx_t *ctx, lv_draw_rect_dsc_t *dsc,
                      lv_color_t color, lv_coord_t x1, lv_coord_t y1,
                      lv_coord_t x2, lv_coord_t y2)
{
  lv_area_t area;

  area.x1 = x1;
  area.y1 = y1;
  area.x2 = x2;
  area.y2 = y2;
  dsc->bg_color = color;
  lv_draw_rect(ctx, dsc, &area);
}

/* 波形、网格与四根游标全部由 LVGL 软件绘制，无整幅 Canvas 缓冲 */
static void wave_draw_event(lv_event_t *e)
{
  const gui_state_t *s = GuiCtrl_State();
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_draw_rect_dsc_t dsc;
  lv_area_t coords;
  uint16_t i;

  lv_obj_get_coords(s_wave, &coords);
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.border_width = 0;
  dsc.radius = 0;

  for (i = 1u; i < (SC_WAVE_W / SC_GRID_STEP); i++)
  {
    lv_coord_t x = (lv_coord_t)(coords.x1 + i * SC_GRID_STEP);
    draw_fill(ctx, &dsc, GUI_FRAME, x, (lv_coord_t)(coords.y1 + 1), x,
              (lv_coord_t)(coords.y2 - 1));
  }
  for (i = 1u; i < (SC_WAVE_H / SC_GRID_STEP); i++)
  {
    lv_coord_t y = (lv_coord_t)(coords.y2 - i * SC_GRID_STEP);
    draw_fill(ctx, &dsc, GUI_FRAME, (lv_coord_t)(coords.x1 + 1), y,
              (lv_coord_t)(coords.x2 - 1), y);
  }

  draw_fill(ctx, &dsc, GUI_TEXT_DIM,
            (lv_coord_t)(coords.x1 + SC_WAVE_W / 2u), coords.y1,
            (lv_coord_t)(coords.x1 + SC_WAVE_W / 2u), coords.y2);
  draw_fill(ctx, &dsc, GUI_TEXT_DIM, coords.x1,
            (lv_coord_t)(coords.y2 - SC_WAVE_H / 2u), coords.x2,
            (lv_coord_t)(coords.y2 - SC_WAVE_H / 2u));

  if (s_wave_valid != 0u)
  {
    for (i = 0u; i < GUI_WAVE_W; i++)
    {
      lv_coord_t x = (lv_coord_t)(coords.x1 + i);
      draw_fill(ctx, &dsc, SC_TRACE_COLOR, x,
                (lv_coord_t)(coords.y2 - s_row_hi[i]), x,
                (lv_coord_t)(coords.y2 - s_row_lo[i]));
    }
  }

  for (i = 0u; i < 2u; i++)
  {
    lv_color_t color = (i == 0u) ? SC_CUR_COLOR0 : SC_CUR_COLOR1;
    lv_coord_t x = (lv_coord_t)(coords.x1 + s->cur_x[i]);
    lv_coord_t y = (lv_coord_t)(coords.y2 - s->cur_y[i]);

    draw_fill(ctx, &dsc, color, x, coords.y1, x, coords.y2);
    draw_fill(ctx, &dsc, color, coords.x1, y, coords.x2, y);
  }
}

/* ---- LVGL 对象与样式 ---- */

static void init_styles(void)
{
  lv_style_init(&s_style_panel);
  lv_style_set_bg_color(&s_style_panel, GUI_PANEL);
  lv_style_set_bg_opa(&s_style_panel, LV_OPA_COVER);
  lv_style_set_border_color(&s_style_panel, GUI_FRAME);
  lv_style_set_border_width(&s_style_panel, 1);
  lv_style_set_border_post(&s_style_panel, 1);
  lv_style_set_pad_all(&s_style_panel, 0);

  lv_style_init(&s_style_header);
  lv_style_set_bg_color(&s_style_header, GUI_ACCENT);
  lv_style_set_bg_opa(&s_style_header, LV_OPA_COVER);
  lv_style_set_text_color(&s_style_header, GUI_PANEL);
  lv_style_set_pad_all(&s_style_header, 0);
  lv_style_set_pad_left(&s_style_header, 3);

  lv_style_init(&s_style_button);
  lv_style_set_bg_color(&s_style_button, GUI_BG);
  lv_style_set_bg_opa(&s_style_button, LV_OPA_COVER);
  lv_style_set_border_color(&s_style_button, GUI_FRAME);
  lv_style_set_border_width(&s_style_button, 1);
  lv_style_set_text_color(&s_style_button, GUI_TEXT);
  lv_style_set_pad_all(&s_style_button, 0);

  lv_style_init(&s_style_button_focused);
  lv_style_set_bg_color(&s_style_button_focused, GUI_ACCENT);
  lv_style_set_text_color(&s_style_button_focused, GUI_PANEL);

  lv_style_init(&s_style_text);
  lv_style_set_text_color(&s_style_text, GUI_TEXT);
  lv_style_set_pad_all(&s_style_text, 0);

  lv_style_init(&s_style_cursor0);
  lv_style_set_bg_color(&s_style_cursor0, GUI_ACCENT);
  lv_style_set_bg_opa(&s_style_cursor0, LV_OPA_COVER);
  lv_style_set_text_color(&s_style_cursor0, GUI_PANEL);
  lv_style_set_pad_all(&s_style_cursor0, 0);

  lv_style_init(&s_style_cursor1);
  lv_style_set_bg_color(&s_style_cursor1, GUI_WARN);
  lv_style_set_bg_opa(&s_style_cursor1, LV_OPA_COVER);
  lv_style_set_text_color(&s_style_cursor1, GUI_PANEL);
  lv_style_set_pad_all(&s_style_cursor1, 0);

  lv_style_init(&s_style_zoom);
  lv_style_set_bg_color(&s_style_zoom, GUI_PANEL);
  lv_style_set_bg_opa(&s_style_zoom, LV_OPA_COVER);
  lv_style_set_border_color(&s_style_zoom, GUI_FRAME);
  lv_style_set_border_width(&s_style_zoom, 1);
  lv_style_set_text_color(&s_style_zoom, GUI_TEXT);
  lv_style_set_text_align(&s_style_zoom, LV_TEXT_ALIGN_CENTER);
  lv_style_set_pad_all(&s_style_zoom, 0);
}

static lv_obj_t *panel_create(uint16_t y_up, uint16_t h, const char *title)
{
  lv_obj_t *panel = lv_obj_create(s_root);
  lv_obj_t *label;

  lv_obj_set_pos(panel, SC_PANEL_X, SC_UP_TO_LV(y_up, h));
  lv_obj_set_size(panel, SC_PANEL_W, h);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_style(panel, &s_style_panel, 0);

  label = lv_label_create(panel);
  lv_obj_add_style(label, &s_style_header, 0);
  lv_obj_set_pos(label, 1, 0);
  lv_obj_set_size(label, SC_PANEL_W - 2u, SC_TITLE_H);
  lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
  lv_label_set_text(label, title);
  return panel;
}

static void button_create(lv_obj_t *parent, gui_focus_t focus,
                          lv_coord_t x, lv_coord_t y, lv_coord_t w)
{
  lv_obj_t *box = lv_obj_create(parent);
  lv_obj_t *label;

  lv_obj_set_pos(box, x, y);
  lv_obj_set_size(box, w, 16);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_style(box, &s_style_button, 0);
  lv_obj_add_style(box, &s_style_button_focused, LV_STATE_FOCUSED);

  label = lv_label_create(box);
  lv_label_set_text(label, "");
  lv_obj_center(label);

  s_buttons[(uint8_t)focus].box = box;
  s_buttons[(uint8_t)focus].label = label;
}

static void create_objects(void)
{
  lv_obj_t *panel;

  s_root = lv_scr_act();
  lv_obj_clear_flag(s_root, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(s_root, GUI_BG, 0);
  lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(s_root, 0, 0);
  init_styles();

  s_wave = lv_obj_create(s_root);
  lv_obj_set_pos(s_wave, SC_WAVE_X, SC_UP_TO_LV(SC_WAVE_Y, SC_WAVE_H));
  lv_obj_set_size(s_wave, SC_WAVE_W, SC_WAVE_H);
  lv_obj_clear_flag(s_wave, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_style(s_wave, &s_style_panel, 0);
  lv_obj_add_event_cb(s_wave, wave_draw_event, LV_EVENT_DRAW_MAIN, NULL);

  /* 作为波形之后的同级对象绘制，透明叠加且不擦除波形 */
  s_meas_label = lv_label_create(s_root);
  lv_obj_add_style(s_meas_label, &s_style_text, 0);
  lv_obj_set_pos(s_meas_label, SC_WAVE_X + 6u,
                 SC_UP_TO_LV(SC_WAVE_Y, SC_WAVE_H) + 2u);
  lv_obj_set_size(s_meas_label, SC_WAVE_W - 12u, 16);
  lv_label_set_long_mode(s_meas_label, LV_LABEL_LONG_CLIP);
  lv_label_set_text(s_meas_label, "A WAIT");

  s_cursor_label[0] = lv_label_create(s_root);
  lv_obj_add_style(s_cursor_label[0], &s_style_cursor0, 0);
  s_cursor_label[1] = lv_label_create(s_root);
  lv_obj_add_style(s_cursor_label[1], &s_style_cursor1, 0);
  s_delta_label = lv_label_create(s_root);
  lv_obj_add_style(s_delta_label, &s_style_text, 0);

  s_zoom_label[0] = lv_label_create(s_root);
  lv_obj_add_style(s_zoom_label[0], &s_style_zoom, 0);
  s_zoom_label[1] = lv_label_create(s_root);
  lv_obj_add_style(s_zoom_label[1], &s_style_zoom, 0);

  {
    uint8_t i;
    for (i = 0u; i < 2u; i++)
    {
      uint16_t y_up = (i == 0u) ? SC_ROW1_Y : SC_ROW2_Y;
      lv_coord_t y = SC_UP_TO_LV(y_up, 16u);
      lv_obj_set_pos(s_cursor_label[i], SC_LABEL_X, y);
      lv_obj_set_size(s_cursor_label[i], SC_LABEL_W, 16);
      lv_label_set_long_mode(s_cursor_label[i], LV_LABEL_LONG_CLIP);
      lv_obj_set_pos(s_zoom_label[i], SC_ZOOM_X, y);
      lv_obj_set_size(s_zoom_label[i], SC_ZOOM_W, 16);
      lv_label_set_long_mode(s_zoom_label[i], LV_LABEL_LONG_CLIP);
    }
  }
  lv_obj_set_pos(s_delta_label, SC_LABEL_X, SC_UP_TO_LV(SC_DELTA_Y, 16u));
  lv_obj_set_size(s_delta_label, SC_LABEL_W, 16);
  lv_label_set_long_mode(s_delta_label, LV_LABEL_LONG_CLIP);

  panel = panel_create(34u, 48u, "Generate");
  button_create(panel, GUI_FOCUS_GEN_WAVE, 2, 16, 84);
  button_create(panel, GUI_FOCUS_GEN_FREQ, 2, 32, 84);

  panel = panel_create(95u, 48u, "Cursor");
  button_create(panel, GUI_FOCUS_CUR_X1, 2, 16, 41);
  button_create(panel, GUI_FOCUS_CUR_X2, 45, 16, 41);
  button_create(panel, GUI_FOCUS_CUR_Y1, 2, 32, 41);
  button_create(panel, GUI_FOCUS_CUR_Y2, 45, 32, 41);

  panel = panel_create(156u, 32u, "Scale");
  button_create(panel, GUI_FOCUS_SCALE_X, 2, 16, 41);
  button_create(panel, GUI_FOCUS_SCALE_Y, 45, 16, 41);

  panel = panel_create(201u, 32u, "Run Mode");
  button_create(panel, GUI_FOCUS_RUNMODE, 2, 16, 84);
}

/* ---- 标签与功能面板更新 ---- */

static void cursor_labels(void)
{
  const gui_state_t *s = GuiCtrl_State();
  char t0[8], v0[8], t1[8], v1[8], dt[8], dv[8];
  char buf[24];
  uint32_t tx0 = time_at(s->cur_x[0]);
  uint32_t tx1 = time_at(s->cur_x[1]);
  uint32_t dx = (tx1 > tx0) ? (tx1 - tx0) : (tx0 - tx1);
  int32_t vy0 = volt_at(s->cur_y[0]);
  int32_t vy1 = volt_at(s->cur_y[1]);

  fmt_time_us(tx0, t0, sizeof(t0));
  fmt_volt_mv(vy0, v0, sizeof(v0));
  fmt_time_us(tx1, t1, sizeof(t1));
  fmt_volt_mv(vy1, v1, sizeof(v1));
  snprintf(buf, sizeof(buf), "x1:%s y1:%s", t0, v0);
  lv_label_set_text(s_cursor_label[0], buf);

  snprintf(buf, sizeof(buf), "x2:%s y2:%s", t1, v1);
  lv_label_set_text(s_cursor_label[1], buf);

  fmt_time_us(dx, dt, sizeof(dt));
  fmt_volt_mv(vy1 - vy0, dv, sizeof(dv));
  snprintf(buf, sizeof(buf), "dx:%s dy:%s", dt, dv);
  lv_label_set_text(s_delta_label, buf);
}

static void zoom_labels(void)
{
  char tbuf[8], vbuf[8];

  fmt_time_us(GuiCtrl_TimeDivUs(), tbuf, sizeof(tbuf));
  fmt_volt_mv((int32_t)GuiCtrl_VoltDivMv(), vbuf, sizeof(vbuf));
  lv_label_set_text(s_zoom_label[0], tbuf);
  lv_label_set_text(s_zoom_label[1], vbuf);
}

static void button_update(gui_focus_t focus, uint8_t on)
{
  char buf[12];
  const char *text = "";

  if ((uint8_t)focus >= SC_BUTTON_CNT)
  {
    return;
  }

  switch (focus)
  {
    case GUI_FOCUS_RUNMODE:   text = GuiCtrl_RunModeName(); break;
    case GUI_FOCUS_SCALE_X:   text = "x"; break;
    case GUI_FOCUS_SCALE_Y:   text = "y"; break;
    case GUI_FOCUS_CUR_X1:    text = "x1"; break;
    case GUI_FOCUS_CUR_X2:    text = "x2"; break;
    case GUI_FOCUS_CUR_Y1:    text = "y1"; break;
    case GUI_FOCUS_CUR_Y2:    text = "y2"; break;
    case GUI_FOCUS_GEN_WAVE:  text = GuiCtrl_GenWaveName(); break;
    case GUI_FOCUS_GEN_FREQ:
      fmt_freq_hz(GuiCtrl_GenFreqHz(), buf, sizeof(buf));
      text = buf;
      break;
    default:
      return;
  }

  lv_label_set_text(s_buttons[(uint8_t)focus].label, text);
  if (on != 0u)
  {
    lv_obj_add_state(s_buttons[(uint8_t)focus].box, LV_STATE_FOCUSED);
  }
  else
  {
    lv_obj_clear_state(s_buttons[(uint8_t)focus].box, LV_STATE_FOCUSED);
  }
}

static void panels_draw_all(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t i;

  for (i = 0u; i < SC_BUTTON_CNT; i++)
  {
    button_update((gui_focus_t)i, (uint8_t)(s->focus == (gui_focus_t)i));
  }

  s_drawn_focus = (uint8_t)s->focus;
  s_drawn_mode = s->run_mode;
  s_drawn_wave = s->gen_wave;
  s_drawn_freq = s->gen_freq_idx;
}

static void panels_update(void)
{
  const gui_state_t *s = GuiCtrl_State();

  if (s->focus != (gui_focus_t)s_drawn_focus)
  {
    button_update((gui_focus_t)s_drawn_focus, 0u);
    button_update(s->focus, 1u);
  }
  else
  {
    if (s->run_mode != s_drawn_mode)
    {
      button_update(GUI_FOCUS_RUNMODE, (uint8_t)(s->focus == GUI_FOCUS_RUNMODE));
    }
    if (s->gen_wave != s_drawn_wave)
    {
      button_update(GUI_FOCUS_GEN_WAVE, (uint8_t)(s->focus == GUI_FOCUS_GEN_WAVE));
    }
    if (s->gen_freq_idx != s_drawn_freq)
    {
      button_update(GUI_FOCUS_GEN_FREQ, (uint8_t)(s->focus == GUI_FOCUS_GEN_FREQ));
    }
  }

  s_drawn_focus = (uint8_t)s->focus;
  s_drawn_mode = s->run_mode;
  s_drawn_wave = s->gen_wave;
  s_drawn_freq = s->gen_freq_idx;
}

static void invalidate_wave_area(lv_coord_t x1, lv_coord_t y1,
                                 lv_coord_t x2, lv_coord_t y2)
{
  lv_area_t area;

  if (s_wave == NULL)
  {
    return;
  }
  area.x1 = x1;
  area.y1 = y1;
  area.x2 = x2;
  area.y2 = y2;
  lv_obj_invalidate_area(s_wave, &area);
}

static void update_cursors_x(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t i;

  for (i = 0u; i < 2u; i++)
  {
    if (s_drawn_x[i] != s->cur_x[i])
    {
      invalidate_wave_area(s_drawn_x[i], 0, s_drawn_x[i], GUI_WAVE_H - 1u);
      invalidate_wave_area(s->cur_x[i], 0, s->cur_x[i], GUI_WAVE_H - 1u);
      s_drawn_x[i] = s->cur_x[i];
    }
  }
}

static void update_cursors_y(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t i;

  for (i = 0u; i < 2u; i++)
  {
    if (s_drawn_y[i] != s->cur_y[i])
    {
      lv_coord_t old_y = (lv_coord_t)(GUI_WAVE_H - 1u - s_drawn_y[i]);
      lv_coord_t new_y = (lv_coord_t)(GUI_WAVE_H - 1u - s->cur_y[i]);
      invalidate_wave_area(0, old_y, GUI_WAVE_W - 1u, old_y);
      invalidate_wave_area(0, new_y, GUI_WAVE_W - 1u, new_y);
      s_drawn_y[i] = s->cur_y[i];
    }
  }
}

/* ---- 对外接口：名称和调用时序保持原样 ---- */

void GuiScope_WaveInvalidate(void)
{
  s_wave_valid = 0u;
  (void)wave_rebuild();
  if (s_wave != NULL)
  {
    lv_obj_invalidate(s_wave);
  }
}

void GuiScope_Update(uint32_t damage)
{
  if ((damage & GUI_DMG_PANELS) != 0u)
  {
    panels_update();
  }
  if ((damage & GUI_DMG_ZOOM) != 0u)
  {
    zoom_labels();
  }
  if ((damage & GUI_DMG_LABELS) != 0u)
  {
    cursor_labels();
  }
  if ((damage & (GUI_DMG_CUR_X1 | GUI_DMG_CUR_X2)) != 0u)
  {
    update_cursors_x();
  }
  if ((damage & (GUI_DMG_CUR_Y1 | GUI_DMG_CUR_Y2)) != 0u)
  {
    update_cursors_y();
  }
}

void GuiScope_Repaint(void)
{
  const gui_state_t *s;

  if (s_root == NULL)
  {
    create_objects();
  }

  s = GuiCtrl_State();
  s_drawn_x[0] = s->cur_x[0];
  s_drawn_x[1] = s->cur_x[1];
  s_drawn_y[0] = s->cur_y[0];
  s_drawn_y[1] = s->cur_y[1];

  GuiScope_WaveInvalidate();
  cursor_labels();
  zoom_labels();
  panels_draw_all();
  scope_measure_text();
  lv_label_set_text(s_meas_label, s_meas);

  Ps_Repaint();
  Dmm_Repaint();
  lv_obj_invalidate(s_root);
}

void GuiScope_DrawWave(void)
{
  uint8_t changed;

  (void)ScopeAcq_GetFrame(&s_frame);
  changed = wave_rebuild();
  scope_measure_text();
  lv_label_set_text(s_meas_label, s_meas);

  if ((changed != 0u) && (s_wave != NULL))
  {
    lv_obj_invalidate(s_wave);
  }
}
