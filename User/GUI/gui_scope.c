/*
 * 示波器整页布局与局部重绘。
 *
 * 坐标使用 lcd.h 的“数学坐标”：原点在左下角，y 传的是形状底边。
 * 屏幕 320x240，分区如下（从下往上）：
 *    y   4.. 28  底栏：稳压电源标签 + 万用表标签
 *    y  38..182  波形画布（216x144，9 列 x 6 行网格）
 *    y 186..202  Δx / Δy 读数
 *    y 204..238  游标标签两行 + 右上角缩放标签
 *    x 228..316  右侧面板列：Run Mode / Scale / Cursor / Generate
 *
 * 所有数值来自 gui_ctrl 的 UI 状态，本文件只负责画。
 */
#include <stdio.h>
#include <string.h>

#include "lcd.h"
#include "lcd_font.h"
#include "GUI/gui_common.h"
#include "GUI/gui_ctrl.h"
#include "GUI/gui_dmm.h"
#include "GUI/gui_ps.h"
#include "GUI/gui_scope.h"
#include "Scope/scope_acq.h"

/* ---- 波形画布 ---- */
#define SC_WAVE_X       8u
#define SC_WAVE_Y      38u
#define SC_WAVE_W      GUI_WAVE_W
#define SC_WAVE_H      GUI_WAVE_H
#define SC_GRID_STEP   24u

/* ---- 游标标签（最坏 20 字符 = 160 px） ---- */
#define SC_LABEL_X      8u
#define SC_LABEL_W    164u
#define SC_ROW1_Y     222u
#define SC_ROW2_Y     204u
#define SC_DELTA_Y    186u

/* ---- 缩放标签 ---- */
#define SC_ZOOM_X     174u
#define SC_ZOOM_W      50u

/* ---- 右侧面板列 ---- */
#define SC_PANEL_X    228u
#define SC_PANEL_W     88u
#define SC_TITLE_H     16u

/* 游标对配色：pair1 蓝、pair2 红，与标签条一致 */
#define SC_CUR_COLOR0  GUI_ACCENT
#define SC_CUR_COLOR1  GUI_WARN

/* 已经画到屏幕上的游标位置，用于擦旧画新 */
static uint8_t s_drawn_x[2];
static uint8_t s_drawn_y[2];

/* -------------------------------------------------------------------------- */
/* 数值格式化                                                                 */
/* -------------------------------------------------------------------------- */

/* 时间：总长 <= 6 字符 */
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

/* 电压：总长 <= 6 字符 */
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

/* 发生器频率：<= 9 字符 */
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

/* 画布内相对列 -> 时间（微秒） */
static uint32_t time_at(uint8_t x_px)
{
  return (uint32_t)(((uint32_t)x_px * GuiCtrl_TimeDivUs()) / SC_GRID_STEP);
}

/* 画布内相对行 -> 电压（毫伏），中心行为 0 */
static int32_t volt_at(uint8_t y_px)
{
  int32_t v = ((int32_t)y_px - (int32_t)(SC_WAVE_H / 2u)) * (int32_t)GuiCtrl_VoltDivMv();

  return v / (int32_t)SC_GRID_STEP;
}

/* -------------------------------------------------------------------------- */
/* 基础绘制                                                                   */
/* -------------------------------------------------------------------------- */

/* 文本水平居中；bg 必须与所在区域底色一致，否则会出现色块 */
static void text_center(uint16_t x, uint16_t w, uint16_t y, const char *s,
                        uint16_t fg, uint16_t bg)
{
  uint16_t tw = (uint16_t)(strlen(s) * GUI_CHAR_W);

  if (tw >= w)
  {
    LCD_DrawStringUp(x, y, s, fg, bg);
    return;
  }
  LCD_DrawStringUp((uint16_t)(x + ((w - tw) / 2u)), y, s, fg, bg);
}

/* 面板外框 + 顶部标题栏（标题栏在面板上方 16 像素） */
static void panel_frame(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                        const char *title)
{
  LCD_FillRectUp(x, y, w, h, GUI_PANEL);
  LCD_FillRectUp((uint16_t)(x + 1u), (uint16_t)(y + h - SC_TITLE_H),
                 (uint16_t)(w - 2u), SC_TITLE_H, GUI_ACCENT);
  LCD_DrawStringUp((uint16_t)(x + 4u), (uint16_t)(y + h - SC_TITLE_H),
                   title, GUI_PANEL, GUI_ACCENT);
  /* 边框最后画，避免被文字的底色擦断 */
  LCD_DrawRectUp(x, y, w, h, GUI_FRAME);
}

/* 面板内按钮：on 非 0 表示选中/焦点（高亮底色） */
static void panel_button(uint16_t x, uint16_t y, uint16_t w, const char *s,
                         uint8_t on)
{
  uint16_t bg = (on != 0u) ? GUI_ACCENT : GUI_BG;
  uint16_t fg = (on != 0u) ? GUI_PANEL : GUI_TEXT;

  LCD_FillRectUp(x, y, w, 16u, bg);
  text_center(x, w, y, s, fg, bg);
  LCD_DrawRectUp(x, y, w, 16u, GUI_FRAME);
}

/* -------------------------------------------------------------------------- */
/* 波形画布与游标                                                             */
/* -------------------------------------------------------------------------- */

/* 画布某一列（相对列）在没有竖直游标时应有的底色 */
static uint16_t col_base(uint16_t rel)
{
  if (rel == (SC_WAVE_W / 2u))
  {
    return GUI_TEXT_DIM;
  }
  if ((rel == 0u) || (rel == (SC_WAVE_W - 1u)))
  {
    return GUI_FRAME;
  }
  if ((rel % SC_GRID_STEP) == 0u)
  {
    return GUI_FRAME;
  }
  return GUI_PANEL;
}

/* 画布某一行（相对行）在没有水平游标时应有的底色 */
static uint16_t row_base(uint16_t rel)
{
  if (rel == (SC_WAVE_H / 2u))
  {
    return GUI_TEXT_DIM;
  }
  if ((rel == 0u) || (rel == (SC_WAVE_H - 1u)))
  {
    return GUI_FRAME;
  }
  if ((rel % SC_GRID_STEP) == 0u)
  {
    return GUI_FRAME;
  }
  return GUI_PANEL;
}

/*
 * 重画一整列（含旧游标擦除）。
 * 逐像素上色：先按“普通列”恢复网格/中心线/边框，再叠加水平游标；
 * 若该列本身就是某根竖直游标，则整列用游标色。
 */
static void wave_paint_column(uint16_t x_abs)
{
  const gui_state_t *s = GuiCtrl_State();
  uint16_t rel = (uint16_t)(x_abs - SC_WAVE_X);
  uint16_t base = col_base(rel);
  uint8_t is_cursor = 0u;
  uint16_t y;

  if (x_abs == (uint16_t)(SC_WAVE_X + s->cur_x[0]))
  {
    base = SC_CUR_COLOR0;
    is_cursor = 1u;
  }
  else if (x_abs == (uint16_t)(SC_WAVE_X + s->cur_x[1]))
  {
    base = SC_CUR_COLOR1;
    is_cursor = 1u;
  }

  for (y = 0u; y < SC_WAVE_H; y++)
  {
    uint16_t color;

    if (is_cursor != 0u)
    {
      color = base;
    }
    else if ((y == 0u) || (y == (SC_WAVE_H - 1u)))
    {
      color = GUI_FRAME;                       /* 上下边框 */
    }
    else if (y == (SC_WAVE_H / 2u))
    {
      color = GUI_TEXT_DIM;                    /* 中心线 */
    }
    else if ((y % SC_GRID_STEP) == 0u)
    {
      color = GUI_FRAME;                       /* 水平网格 */
    }
    else
    {
      color = base;
    }

    /* 水平游标压在最上层 */
    if (y == s->cur_y[0])
    {
      color = SC_CUR_COLOR0;
    }
    else if (y == s->cur_y[1])
    {
      color = SC_CUR_COLOR1;
    }

    LCD_DrawPixelUp(x_abs, (uint16_t)(SC_WAVE_Y + y), color);
  }
}

/* 重画一整行（含旧游标擦除） */
static void wave_paint_row(uint16_t y_abs)
{
  const gui_state_t *s = GuiCtrl_State();
  uint16_t rel = (uint16_t)(y_abs - SC_WAVE_Y);
  uint16_t base = row_base(rel);
  uint8_t is_cursor = 0u;
  uint16_t i;

  if (y_abs == (uint16_t)(SC_WAVE_Y + s->cur_y[0]))
  {
    base = SC_CUR_COLOR0;
    is_cursor = 1u;
  }
  else if (y_abs == (uint16_t)(SC_WAVE_Y + s->cur_y[1]))
  {
    base = SC_CUR_COLOR1;
    is_cursor = 1u;
  }

  /* 一次 FillRect 铺满整行 */
  LCD_DrawHLineUp(SC_WAVE_X, y_abs, SC_WAVE_W, base);

  if (is_cursor == 0u)
  {
    /* 补回被这一行覆盖的竖网格、中心线、左右边框 */
    LCD_DrawPixelUp(SC_WAVE_X, y_abs, GUI_FRAME);
    LCD_DrawPixelUp((uint16_t)(SC_WAVE_X + SC_WAVE_W - 1u), y_abs, GUI_FRAME);
    for (i = 1u; i < (SC_WAVE_W / SC_GRID_STEP); i++)
    {
      LCD_DrawPixelUp((uint16_t)(SC_WAVE_X + i * SC_GRID_STEP), y_abs, GUI_FRAME);
    }
    LCD_DrawPixelUp((uint16_t)(SC_WAVE_X + SC_WAVE_W / 2u), y_abs, GUI_TEXT_DIM);
  }

  /* 竖游标压在最上层 */
  LCD_DrawPixelUp((uint16_t)(SC_WAVE_X + s->cur_x[0]), y_abs, SC_CUR_COLOR0);
  LCD_DrawPixelUp((uint16_t)(SC_WAVE_X + s->cur_x[1]), y_abs, SC_CUR_COLOR1);
}

/* 画布底：外框、网格、中心十字线，再按状态画 4 根游标 */
static void wave_canvas(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint16_t i;

  LCD_FillRectUp(SC_WAVE_X, SC_WAVE_Y, SC_WAVE_W, SC_WAVE_H, GUI_PANEL);
  LCD_DrawRectUp(SC_WAVE_X, SC_WAVE_Y, SC_WAVE_W, SC_WAVE_H, GUI_FRAME);

  for (i = 1u; i < (SC_WAVE_W / SC_GRID_STEP); i++)
  {
    LCD_DrawVLineUp((uint16_t)(SC_WAVE_X + i * SC_GRID_STEP),
                    SC_WAVE_Y, SC_WAVE_H, GUI_FRAME);
  }
  for (i = 1u; i < (SC_WAVE_H / SC_GRID_STEP); i++)
  {
    LCD_DrawHLineUp(SC_WAVE_X, (uint16_t)(SC_WAVE_Y + i * SC_GRID_STEP),
                    SC_WAVE_W, GUI_FRAME);
  }

  LCD_DrawVLineUp((uint16_t)(SC_WAVE_X + SC_WAVE_W / 2u),
                  SC_WAVE_Y, SC_WAVE_H, GUI_TEXT_DIM);
  LCD_DrawHLineUp(SC_WAVE_X, (uint16_t)(SC_WAVE_Y + SC_WAVE_H / 2u),
                  SC_WAVE_W, GUI_TEXT_DIM);

  s_drawn_x[0] = s->cur_x[0];
  s_drawn_x[1] = s->cur_x[1];
  s_drawn_y[0] = s->cur_y[0];
  s_drawn_y[1] = s->cur_y[1];

  wave_paint_column((uint16_t)(SC_WAVE_X + s_drawn_x[0]));
  wave_paint_column((uint16_t)(SC_WAVE_X + s_drawn_x[1]));
  wave_paint_row((uint16_t)(SC_WAVE_Y + s_drawn_y[0]));
  wave_paint_row((uint16_t)(SC_WAVE_Y + s_drawn_y[1]));
}

/* 游标移动：只重画旧位置与新位置 */
static void update_cursors_x(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t i;

  for (i = 0u; i < 2u; i++)
  {
    if (s_drawn_x[i] != s->cur_x[i])
    {
      uint8_t old = s_drawn_x[i];

      s_drawn_x[i] = s->cur_x[i];
      wave_paint_column((uint16_t)(SC_WAVE_X + old));
      wave_paint_column((uint16_t)(SC_WAVE_X + s_drawn_x[i]));
    }
  }

  /* 局部擦除会覆盖波形，作废校验和让下一帧整幅重画 */
  GuiScope_WaveInvalidate();
}

static void update_cursors_y(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t i;

  for (i = 0u; i < 2u; i++)
  {
    if (s_drawn_y[i] != s->cur_y[i])
    {
      uint8_t old = s_drawn_y[i];

      s_drawn_y[i] = s->cur_y[i];
      wave_paint_row((uint16_t)(SC_WAVE_Y + old));
      wave_paint_row((uint16_t)(SC_WAVE_Y + s_drawn_y[i]));
    }
  }

  GuiScope_WaveInvalidate();
}

/* -------------------------------------------------------------------------- */
/* 标签                                                                       */
/* -------------------------------------------------------------------------- */

/* 左上：两条游标标签 + Δ 读数 */
static void cursor_labels(void)
{
  const gui_state_t *s = GuiCtrl_State();
  char t0[8], v0[8], t1[8], v1[8], dt[8], dv[8];
  char buf[24];
  uint32_t tx0, tx1, dx;
  int32_t vy0, vy1;

  tx0 = time_at(s->cur_x[0]);
  tx1 = time_at(s->cur_x[1]);
  vy0 = volt_at(s->cur_y[0]);
  vy1 = volt_at(s->cur_y[1]);

  fmt_time_us(tx0, t0, sizeof(t0));
  fmt_volt_mv(vy0, v0, sizeof(v0));
  fmt_time_us(tx1, t1, sizeof(t1));
  fmt_volt_mv(vy1, v1, sizeof(v1));

  snprintf(buf, sizeof(buf), "x1:%s y1:%s", t0, v0);
  LCD_FillRectUp(SC_LABEL_X, SC_ROW1_Y, SC_LABEL_W, 16u, SC_CUR_COLOR0);
  LCD_DrawStringUp(SC_LABEL_X, SC_ROW1_Y, buf, GUI_PANEL, SC_CUR_COLOR0);

  snprintf(buf, sizeof(buf), "x2:%s y2:%s", t1, v1);
  LCD_FillRectUp(SC_LABEL_X, SC_ROW2_Y, SC_LABEL_W, 16u, SC_CUR_COLOR1);
  LCD_DrawStringUp(SC_LABEL_X, SC_ROW2_Y, buf, GUI_PANEL, SC_CUR_COLOR1);

  dx = (tx1 > tx0) ? (tx1 - tx0) : (tx0 - tx1);
  fmt_time_us(dx, dt, sizeof(dt));
  fmt_volt_mv(vy1 - vy0, dv, sizeof(dv));
  snprintf(buf, sizeof(buf), "dx:%s dy:%s", dt, dv);

  /* 长度会变，先整行清底再写 */
  LCD_FillRectUp(SC_LABEL_X, SC_DELTA_Y, SC_LABEL_W, 16u, GUI_BG);
  LCD_DrawStringUp(SC_LABEL_X, SC_DELTA_Y, buf, GUI_TEXT, GUI_BG);
}

/* 右上：时间/格 与 电压/格 */
static void zoom_labels(void)
{
  char tbuf[8], vbuf[8];

  fmt_time_us(GuiCtrl_TimeDivUs(), tbuf, sizeof(tbuf));
  fmt_volt_mv((int32_t)GuiCtrl_VoltDivMv(), vbuf, sizeof(vbuf));

  LCD_FillRectUp(SC_ZOOM_X, SC_ROW1_Y, SC_ZOOM_W, 16u, GUI_PANEL);
  text_center(SC_ZOOM_X, SC_ZOOM_W, SC_ROW1_Y, tbuf, GUI_TEXT, GUI_PANEL);
  LCD_DrawRectUp(SC_ZOOM_X, SC_ROW1_Y, SC_ZOOM_W, 16u, GUI_FRAME);

  LCD_FillRectUp(SC_ZOOM_X, SC_ROW2_Y, SC_ZOOM_W, 16u, GUI_PANEL);
  text_center(SC_ZOOM_X, SC_ZOOM_W, SC_ROW2_Y, vbuf, GUI_TEXT, GUI_PANEL);
  LCD_DrawRectUp(SC_ZOOM_X, SC_ROW2_Y, SC_ZOOM_W, 16u, GUI_FRAME);
}

/* -------------------------------------------------------------------------- */
/* 右侧面板：外框只在整页重绘时画，按键只重画变化的按钮                        */
/* -------------------------------------------------------------------------- */

/* 已画到屏幕上的按钮状态，用于增量刷新 */
static uint8_t s_drawn_focus = 0xFFu;
static uint8_t s_drawn_mode  = 0xFFu;
static uint8_t s_drawn_wave  = 0xFFu;
static uint8_t s_drawn_freq  = 0xFFu;

/* 四个面板的外框与标题栏 */
static void panels_draw_frame(void)
{
  panel_frame(SC_PANEL_X, 34u, SC_PANEL_W, 48u, "Generate");
  panel_frame(SC_PANEL_X, 95u, SC_PANEL_W, 48u, "Cursor");
  panel_frame(SC_PANEL_X, 156u, SC_PANEL_W, 32u, "Scale");
  panel_frame(SC_PANEL_X, 201u, SC_PANEL_W, 32u, "Run Mode");
}

/* 画某个焦点对应的按钮；on 非 0 表示高亮 */
static void draw_focus_button(gui_focus_t f, uint8_t on)
{
  switch (f)
  {
    case GUI_FOCUS_RUNMODE:
      panel_button(230u, 201u, 84u, GuiCtrl_RunModeName(), on);
      break;
    case GUI_FOCUS_SCALE_X:
      panel_button(230u, 156u, 41u, "x", on);
      break;
    case GUI_FOCUS_SCALE_Y:
      panel_button(273u, 156u, 41u, "y", on);
      break;
    case GUI_FOCUS_CUR_X1:
      panel_button(230u, 111u, 41u, "x1", on);
      break;
    case GUI_FOCUS_CUR_X2:
      panel_button(273u, 111u, 41u, "x2", on);
      break;
    case GUI_FOCUS_CUR_Y1:
      panel_button(230u, 95u, 41u, "y1", on);
      break;
    case GUI_FOCUS_CUR_Y2:
      panel_button(273u, 95u, 41u, "y2", on);
      break;
    case GUI_FOCUS_GEN_WAVE:
      panel_button(230u, 50u, 84u, GuiCtrl_GenWaveName(), on);
      break;
    case GUI_FOCUS_GEN_FREQ:
    {
      char buf[12];

      fmt_freq_hz(GuiCtrl_GenFreqHz(), buf, sizeof(buf));
      panel_button(230u, 34u, 84u, buf, on);
      break;
    }
    default:
      break;
  }
}

/* 整页重绘：外框 + 全部按钮 */
static void panels_draw_all(void)
{
  const gui_state_t *s = GuiCtrl_State();

  panels_draw_frame();

  draw_focus_button(GUI_FOCUS_RUNMODE, (uint8_t)(s->focus == GUI_FOCUS_RUNMODE));
  draw_focus_button(GUI_FOCUS_GEN_WAVE, (uint8_t)(s->focus == GUI_FOCUS_GEN_WAVE));
  draw_focus_button(GUI_FOCUS_GEN_FREQ, (uint8_t)(s->focus == GUI_FOCUS_GEN_FREQ));
  draw_focus_button(GUI_FOCUS_CUR_X1, (uint8_t)(s->focus == GUI_FOCUS_CUR_X1));
  draw_focus_button(GUI_FOCUS_CUR_X2, (uint8_t)(s->focus == GUI_FOCUS_CUR_X2));
  draw_focus_button(GUI_FOCUS_CUR_Y1, (uint8_t)(s->focus == GUI_FOCUS_CUR_Y1));
  draw_focus_button(GUI_FOCUS_CUR_Y2, (uint8_t)(s->focus == GUI_FOCUS_CUR_Y2));
  draw_focus_button(GUI_FOCUS_SCALE_X, (uint8_t)(s->focus == GUI_FOCUS_SCALE_X));
  draw_focus_button(GUI_FOCUS_SCALE_Y, (uint8_t)(s->focus == GUI_FOCUS_SCALE_Y));

  s_drawn_focus = (uint8_t)s->focus;
  s_drawn_mode = s->run_mode;
  s_drawn_wave = s->gen_wave;
  s_drawn_freq = s->gen_freq_idx;
}

/* 按键后只重画外观真正变化的按钮（最多 2 个） */
static void panels_update(void)
{
  const gui_state_t *s = GuiCtrl_State();
  uint8_t focus_changed = (uint8_t)(s->focus != (gui_focus_t)s_drawn_focus);

  if (focus_changed != 0u)
  {
    /* 旧焦点取消高亮，新焦点高亮 */
    draw_focus_button((gui_focus_t)s_drawn_focus, 0u);
    draw_focus_button(s->focus, 1u);
  }
  else
  {
    /* 焦点不变，只重画内容变化的那个按钮（保持它的高亮） */
    if (s->run_mode != s_drawn_mode)
    {
      draw_focus_button(GUI_FOCUS_RUNMODE,
                        (uint8_t)(s->focus == GUI_FOCUS_RUNMODE));
    }
    if (s->gen_wave != s_drawn_wave)
    {
      draw_focus_button(GUI_FOCUS_GEN_WAVE,
                        (uint8_t)(s->focus == GUI_FOCUS_GEN_WAVE));
    }
    if (s->gen_freq_idx != s_drawn_freq)
    {
      draw_focus_button(GUI_FOCUS_GEN_FREQ,
                        (uint8_t)(s->focus == GUI_FOCUS_GEN_FREQ));
    }
  }

  s_drawn_focus = (uint8_t)s->focus;
  s_drawn_mode = s->run_mode;
  s_drawn_wave = s->gen_wave;
  s_drawn_freq = s->gen_freq_idx;
}

/* -------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* -------------------------------------------------------------------------- */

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
  LCD_FillRectUp(0u, 0u, LCD_WIDTH, LCD_HEIGHT, GUI_BG);

  wave_canvas();
  GuiScope_WaveInvalidate();
  cursor_labels();
  zoom_labels();
  panels_draw_frame();
  panels_draw_all();

  /* 底栏两个读数标签 */
  Ps_Repaint();
  Dmm_Repaint();
}

/* -------------------------------------------------------------------------- */
/* 实时波形                                                                   */
/* -------------------------------------------------------------------------- */

#define SC_TRACE_COLOR   GUI_OK

/* 本帧数据与逐行校验和：内容相同就不重发 SPI */
static scope_frame_t s_frame;
static uint16_t s_row_sum[GUI_WAVE_H];
static uint8_t  s_row_valid[GUI_WAVE_H];

void GuiScope_WaveInvalidate(void)
{
  memset(s_row_valid, 0, sizeof(s_row_valid));
}

/* ADC 码值 -> 画布相对行（0 底边，144 顶边），中心行 = 72
 * 前端标定：输入 mV = 2 × Vadc - 2500，Vadc = code × VDDA / 4095 */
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

/* 画布底色：边框、格线、中心十字 */
static uint16_t wave_cell_color(uint16_t x, uint16_t rel)
{
  if ((rel == 0u) || (rel == (GUI_WAVE_H - 1u)) ||
      (x == 0u) || (x == (GUI_WAVE_W - 1u)))
  {
    return GUI_FRAME;
  }
  if ((rel == (GUI_WAVE_H / 2u)) || (x == (GUI_WAVE_W / 2u)))
  {
    return GUI_TEXT_DIM;
  }
  if (((rel % SC_GRID_STEP) == 0u) || ((x % SC_GRID_STEP) == 0u))
  {
    return GUI_FRAME;
  }
  return GUI_PANEL;
}

/* ---- 画布内读数（Vpp + 触发状态）：直接叠进行缓冲，背景透明 ---- */
#define SC_MEAS_TX   6u                                  /* 相对画布左边界 */
#define SC_MEAS_TY   (SC_WAVE_Y + GUI_WAVE_H - 18u)      /* 文字底边（Up 坐标） */

static char    s_meas[20];
static uint8_t s_meas_len;

/* 按当前帧生成读数文字；不再单独往屏幕写，避免擦掉波形顶部 */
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
    /* 前端增益 0.5：输入 mV = 2 × (code × VDDA / 4095) */
    vpp_mv = (2 * (int32_t)s_frame.vpp_code * (int32_t)ScopeAcq_VddaMv()) / 4095;
    fmt_volt_mv(vpp_mv, vb, sizeof(vb));
    (void)snprintf(buf, sizeof(buf), "Vpp:%s", vb);
  }

  /* T = 本帧按 PA3 触发沿对齐，A = Auto 强制采集（相位随机，会左右跳） */
  (void)snprintf(s_meas, sizeof(s_meas), "%c %s",
                 ((s_frame.valid != 0u) && (s_frame.triggered != 0u)) ? 'T' : 'A',
                 buf);
  s_meas_len = (uint8_t)strlen(s_meas);
}

/*
 * 只画字形像素、背景保持原样：读数不再需要清底，
 * 波形（尤其方波顶部）也不会被整条色带擦掉。
 */
static void wave_overlay_text(uint16_t *line, uint16_t rel)
{
  uint16_t up_y = (uint16_t)(SC_WAVE_Y + rel);
  uint16_t i;
  uint8_t row;

  if ((s_meas_len == 0u) || (up_y < SC_MEAS_TY) ||
      (up_y > (uint16_t)(SC_MEAS_TY + LCD_FONT_HEIGHT - 1u)))
  {
    return;
  }

  row = (uint8_t)((uint16_t)(SC_MEAS_TY + LCD_FONT_HEIGHT - 1u) - up_y);

  for (i = 0u; i < s_meas_len; i++)
  {
    uint8_t ch = (uint8_t)s_meas[i];
    uint8_t bits;
    uint8_t col;
    uint16_t base = (uint16_t)(SC_MEAS_TX + i * 8u);

    if ((ch < LCD_FONT_FIRST) || (ch > LCD_FONT_LAST))
    {
      continue;
    }

    bits = lcd_font8x16[ch - LCD_FONT_FIRST][row];
    for (col = 0u; col < 8u; col++)
    {
      if (((bits & (uint8_t)(0x80u >> col)) != 0u) &&
          ((uint16_t)(base + col) < GUI_WAVE_W))
      {
        line[base + col] = GUI_TEXT;
      }
    }
  }
}

/* 上一帧 row_lo/row_hi 的校验和：检测波形是否整体变了（包括水平移位） */
static uint16_t s_last_row_chk;

void GuiScope_DrawWave(void)
{
  const gui_state_t *s = GuiCtrl_State();
  static int16_t row_lo[SCOPE_COL_NUM];
  static int16_t row_hi[SCOPE_COL_NUM];
  uint16_t *line = LCD_GetLineBuffer();
  uint8_t have = ScopeAcq_GetFrame(&s_frame);
  uint16_t x;
  uint16_t rel;
  uint16_t sum;
  uint16_t row_chk;

  scope_measure_text();   /* 本帧读数文字，稍后直接叠进行缓冲 */

  if (have != 0u)
  {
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
      row_lo[x] = lo;
      row_hi[x] = hi;
    }

    /*
     * 相邻列补竖线：把本列延伸到上一列最近的端点。
     * 否则斜率较大时列与列之间会出现缺口（尤其方波边沿）。
     */
    for (x = 1u; x < GUI_WAVE_W; x++)
    {
      if (row_lo[x] > row_hi[x - 1u])
      {
        row_lo[x] = row_hi[x - 1u];
      }
      if (row_hi[x] < row_lo[x - 1u])
      {
        row_hi[x] = row_lo[x - 1u];
      }
    }

    /*
     * 帧级校验：对 row_lo/row_hi 做 XOR 加和。
     * 只要波形整体有任何变化（包括水平移位、频率变化、幅度变化），
     * row_lo/row_hi 的值就会变，校验和就会变。
     *
     * 为什么不能用行级颜色累加做校验？
     *   对称波形（正弦、方波、三角）水平移位 1 列后，每行 trace/panel
     *   的数量不变，简单累加得到的 sum 也不变 → 去重误判为"没变化"，
     *   跳过推送 → 旧像素残留。
     */
    row_chk = 0u;
    for (x = 0u; x < GUI_WAVE_W; x++)
    {
      row_chk = (uint16_t)(row_chk ^
                           (uint16_t)(row_lo[x] + row_hi[x]));
    }
    if (row_chk != s_last_row_chk)
    {
      s_last_row_chk = row_chk;
      /* 波形整体变了：强制所有行重画，把上一帧残留的旧像素清掉 */
      memset(s_row_valid, 0, sizeof(s_row_valid));
    }
  }

  for (rel = 0u; rel < GUI_WAVE_H; rel++)
  {
    sum = 0u;

    for (x = 0u; x < GUI_WAVE_W; x++)
    {
      uint16_t c = wave_cell_color(x, rel);

      if ((have != 0u) && (rel >= (uint16_t)row_lo[x]) && (rel <= (uint16_t)row_hi[x]))
      {
        c = SC_TRACE_COLOR;
      }

      /* 水平游标整行覆盖，竖直游标整列覆盖 */
      if (rel == s->cur_y[0])
      {
        c = SC_CUR_COLOR0;
      }
      else if (rel == s->cur_y[1])
      {
        c = SC_CUR_COLOR1;
      }
      else if (x == s->cur_x[0])
      {
        c = SC_CUR_COLOR0;
      }
      else if (x == s->cur_x[1])
      {
        c = SC_CUR_COLOR1;
      }

      line[x] = c;
    }

    wave_overlay_text(line, rel);

    for (x = 0u; x < GUI_WAVE_W; x++)
    {
      sum = (uint16_t)(sum + line[x]);
    }

    if ((s_row_valid[rel] == 0u) || (s_row_sum[rel] != sum))
    {
      s_row_sum[rel] = sum;
      s_row_valid[rel] = 1u;
      LCD_PushLine(SC_WAVE_X,
                   (uint16_t)(LCD_HEIGHT - 1u - (SC_WAVE_Y + rel)),
                   GUI_WAVE_W);
    }
  }
}

