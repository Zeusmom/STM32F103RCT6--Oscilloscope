#include <stddef.h>

#include "FreeRTOS.h"
#include "queue.h"

#include "main.h"
#include "key.h"
#include "Scope/scope_acq.h"
#include "GUI/gui.h"
#include "GUI/gui_ctrl.h"

#define GUI_KEY_QUEUE_LEN   8u

/* ---- 档位表 ---- */

/* 时间/格（微秒），从慢到快 */
static const uint32_t s_time_div_us[] =
{
  5000000u, 2000000u, 1000000u, 500000u, 200000u, 100000u,
   50000u,   20000u,   10000u,   5000u,   2000u,   1000u,
     500u,     200u,     100u,    50u,     20u,     10u
};
#define TIME_DIV_CNT   ((uint8_t)(sizeof(s_time_div_us) / sizeof(s_time_div_us[0])))

/* 电压/格（毫伏），从大到小 */
static const uint32_t s_volt_div_mv[] =
{
  5000u, 2000u, 1000u, 500u, 200u, 100u, 50u, 20u, 10u
};
#define VOLT_DIV_CNT   ((uint8_t)(sizeof(s_volt_div_mv) / sizeof(s_volt_div_mv[0])))

/* 运行模式名 */
static const char *const s_mode_name[] = { "Auto", "Normal", "Single", "Stop" };
#define RUN_MODE_CNT   ((uint8_t)(sizeof(s_mode_name) / sizeof(s_mode_name[0])))

/* 输出波形名，0 = OFF */
static const char *const s_wave_name[] = { "OFF", "Sin", "Triangle", "Square", "Sawtooth" };
#define GEN_WAVE_CNT   ((uint8_t)(sizeof(s_wave_name) / sizeof(s_wave_name[0])))

/* 波形发生器频率（Hz） */
static const uint32_t s_gen_freq_hz[] =
{
  1u, 2u, 5u, 10u, 20u, 50u, 100u, 200u, 500u,
  1000u, 2000u, 5000u, 10000u, 20000u, 50000u
};
#define GEN_FREQ_CNT   ((uint8_t)(sizeof(s_gen_freq_hz) / sizeof(s_gen_freq_hz[0])))

/* ---- 内部状态 ---- */

static gui_state_t s_st;
static QueueHandle_t s_queue = NULL;

static uint8_t step_clamp(uint8_t v, int8_t dir, uint8_t max_v)
{
  if (dir > 0)
  {
    return (v < max_v) ? (uint8_t)(v + 1u) : v;
  }
  return (v > 0u) ? (uint8_t)(v - 1u) : v;
}

/* 各波形能输出的最高频率档位：Sin 5kHz、Triangle 10kHz、Square 50kHz */
static uint8_t gen_freq_max_idx(uint8_t wave)
{
  switch (wave)
  {
    case 1u: return 11u;
    case 2u: return 12u;
    case 3u: return 14u;
    default: return (uint8_t)(GEN_FREQ_CNT - 1u);
  }
}

/* 运行模式变化后同步采样链路 */
static void apply_run_mode(void)
{
  ScopeAcq_SetAuto((uint8_t)(s_st.run_mode == (uint8_t)GUI_RUN_AUTO));

  if (s_st.run_mode == (uint8_t)GUI_RUN_STOP)
  {
    ScopeAcq_Stop();
  }
  else
  {
    ScopeAcq_Start();
  }
}

/* 返回本次按键造成的重绘区域 */
static uint32_t step_value(int8_t dir)
{
  switch (s_st.focus)
  {
    case GUI_FOCUS_RUNMODE:
      s_st.run_mode = step_clamp(s_st.run_mode, dir, (uint8_t)(RUN_MODE_CNT - 1u));
      apply_run_mode();
      return GUI_DMG_PANELS;

    case GUI_FOCUS_SCALE_X:
      s_st.time_div_idx = step_clamp(s_st.time_div_idx, dir, (uint8_t)(TIME_DIV_CNT - 1u));
      ScopeAcq_SetTimebase(s_time_div_us[s_st.time_div_idx]);
      GuiScope_WaveInvalidate();
      return GUI_DMG_ZOOM | GUI_DMG_LABELS;

    case GUI_FOCUS_SCALE_Y:
      s_st.volt_div_idx = step_clamp(s_st.volt_div_idx, dir, (uint8_t)(VOLT_DIV_CNT - 1u));
      GuiScope_WaveInvalidate();
      return GUI_DMG_ZOOM | GUI_DMG_LABELS;

    case GUI_FOCUS_CUR_X1:
      s_st.cur_x[0] = step_clamp(s_st.cur_x[0], dir, (uint8_t)(GUI_WAVE_W - 1u));
      return GUI_DMG_CUR_X1 | GUI_DMG_LABELS;

    case GUI_FOCUS_CUR_X2:
      s_st.cur_x[1] = step_clamp(s_st.cur_x[1], dir, (uint8_t)(GUI_WAVE_W - 1u));
      return GUI_DMG_CUR_X2 | GUI_DMG_LABELS;

    case GUI_FOCUS_CUR_Y1:
      s_st.cur_y[0] = step_clamp(s_st.cur_y[0], dir, (uint8_t)(GUI_WAVE_H - 1u));
      return GUI_DMG_CUR_Y1 | GUI_DMG_LABELS;

    case GUI_FOCUS_CUR_Y2:
      s_st.cur_y[1] = step_clamp(s_st.cur_y[1], dir, (uint8_t)(GUI_WAVE_H - 1u));
      return GUI_DMG_CUR_Y2 | GUI_DMG_LABELS;

    case GUI_FOCUS_GEN_WAVE:
    {
      uint8_t n = GEN_WAVE_CNT;
      /* 波形循环：OFF -> Sin -> Triangle -> Square -> OFF */
      if (dir > 0)
      {
        s_st.gen_wave = (uint8_t)((s_st.gen_wave + 1u) % n);
      }
      else
      {
        s_st.gen_wave = (uint8_t)((s_st.gen_wave + n - 1u) % n);
      }
      /* 换波形后频率可能超出新波形上限，回退到上限档 */
      if (s_st.gen_freq_idx > gen_freq_max_idx(s_st.gen_wave))
      {
        s_st.gen_freq_idx = gen_freq_max_idx(s_st.gen_wave);
      }
      ScopeGen_Apply(s_st.gen_wave, s_gen_freq_hz[s_st.gen_freq_idx]);
      return GUI_DMG_PANELS;
    }

    case GUI_FOCUS_GEN_FREQ:
      s_st.gen_freq_idx = step_clamp(s_st.gen_freq_idx, dir,
                                     gen_freq_max_idx(s_st.gen_wave));
      ScopeGen_Apply(s_st.gen_wave, s_gen_freq_hz[s_st.gen_freq_idx]);
      return GUI_DMG_PANELS;

    default:
      return 0u;
  }
}

static uint32_t apply_key(key_id_t key)
{
  switch (key)
  {
    case KEY_ID_KEY1:
      /* 第一次只把焦点落到 Run Mode；已在 Run Mode 上才循环换模式 */
      if (s_st.focus != GUI_FOCUS_RUNMODE)
      {
        s_st.focus = GUI_FOCUS_RUNMODE;
      }
      else
      {
        s_st.run_mode = (uint8_t)((s_st.run_mode + 1u) % RUN_MODE_CNT);
        apply_run_mode();
      }
      return GUI_DMG_PANELS;

    case KEY_ID_KEY2:
      /* 焦点在 Scale 的 x / y 之间切换 */
      s_st.focus = (s_st.focus == GUI_FOCUS_SCALE_X) ? GUI_FOCUS_SCALE_Y
                                                     : GUI_FOCUS_SCALE_X;
      return GUI_DMG_PANELS;

    case KEY_ID_KEY3:
      /* 焦点在 4 个游标之间循环 */
      switch (s_st.focus)
      {
        case GUI_FOCUS_CUR_X1: s_st.focus = GUI_FOCUS_CUR_X2; break;
        case GUI_FOCUS_CUR_X2: s_st.focus = GUI_FOCUS_CUR_Y1; break;
        case GUI_FOCUS_CUR_Y1: s_st.focus = GUI_FOCUS_CUR_Y2; break;
        default:               s_st.focus = GUI_FOCUS_CUR_X1; break;
      }
      return GUI_DMG_PANELS;

    case KEY_ID_KEY4:
      /* Generate 内部切换：波形 -> 频率 -> 波形；从别处进入时先选波形 */
      if (s_st.focus == GUI_FOCUS_GEN_WAVE)
      {
        s_st.focus = GUI_FOCUS_GEN_FREQ;
      }
      else
      {
        s_st.focus = GUI_FOCUS_GEN_WAVE;
      }
      return GUI_DMG_PANELS;

    case KEY_ID_UP:
      return step_value(1);

    case KEY_ID_DOWN:
      return step_value(-1);

    default:
      return 0u;
  }
}

void GuiCtrl_Init(void)
{
  if (s_queue == NULL)
  {
    s_queue = xQueueCreate(GUI_KEY_QUEUE_LEN, sizeof(uint8_t));
  }

  s_st.run_mode = 0u;       /* Auto */
  s_st.time_div_idx = 9u;   /* 5 ms/格 */
  s_st.volt_div_idx = 2u;   /* 1 V/格 */
  s_st.cur_x[0] = 48u;
  s_st.cur_x[1] = 168u;
  s_st.cur_y[0] = 96u;
  s_st.cur_y[1] = 48u;
  s_st.gen_wave = 0u;       /* OFF */
  s_st.gen_freq_idx = 9u;   /* 1 kHz */
  s_st.focus = GUI_FOCUS_RUNMODE;
}

void GuiCtrl_PostKey(key_id_t key)
{
  uint8_t k = (uint8_t)key;

  if (s_queue != NULL)
  {
    (void)xQueueSend(s_queue, &k, 0u);
  }
  GUI_SetDirty(GUI_EVT_KEY);
}

uint32_t GuiCtrl_ProcessKeys(void)
{
  uint32_t damage = 0u;
  uint8_t k;

  if (s_queue == NULL)
  {
    return 0u;
  }

  while (xQueueReceive(s_queue, &k, 0u) == pdPASS)
  {
    damage |= apply_key((key_id_t)k);
  }

  return damage;
}

const gui_state_t *GuiCtrl_State(void)
{
  return &s_st;
}

uint32_t GuiCtrl_TimeDivUs(void)
{
  return s_time_div_us[s_st.time_div_idx];
}

uint32_t GuiCtrl_VoltDivMv(void)
{
  return s_volt_div_mv[s_st.volt_div_idx];
}

uint32_t GuiCtrl_GenFreqHz(void)
{
  return s_gen_freq_hz[s_st.gen_freq_idx];
}

const char *GuiCtrl_RunModeName(void)
{
  return s_mode_name[s_st.run_mode];
}

const char *GuiCtrl_GenWaveName(void)
{
  return s_wave_name[s_st.gen_wave];
}

/* 默认空实现；scope_gen.c 提供同名强符号即可接管 */
__weak void ScopeGen_Apply(uint8_t wave, uint32_t freq_hz)
{
  (void)wave;
  (void)freq_hz;
}
