#ifndef GUI_CTRL_H_
#define GUI_CTRL_H_

#include <stdint.h>

#include "key.h"
#include "GUI/gui_scope.h"

/*
 * 示波器页面的 UI 状态机。
 * 只负责“焦点 + 数值 + 档位表”，不碰 LCD；按键事件由 KeyTask 入队，
 * LcdTask 调 GuiCtrl_ProcessKeys() 排空并拿到需要重绘的区域。
 */

typedef enum
{
  GUI_RUN_AUTO = 0,
  GUI_RUN_NORMAL,
  GUI_RUN_SINGLE,
  GUI_RUN_STOP
} gui_run_mode_t;

typedef enum
{
  GUI_FOCUS_RUNMODE = 0,
  GUI_FOCUS_SCALE_X,
  GUI_FOCUS_SCALE_Y,
  GUI_FOCUS_CUR_X1,
  GUI_FOCUS_CUR_X2,
  GUI_FOCUS_CUR_Y1,
  GUI_FOCUS_CUR_Y2,
  GUI_FOCUS_GEN_WAVE,
  GUI_FOCUS_GEN_FREQ
} gui_focus_t;

typedef struct
{
  uint8_t     run_mode;      /* 0 Auto, 1 Normal, 2 Single, 3 Stop */
  uint8_t     time_div_idx;  /* 时间/格 档位索引 */
  uint8_t     volt_div_idx;  /* 电压/格 档位索引 */
  uint8_t     cur_x[2];      /* 画布内相对列 0..GUI_WAVE_W-1 */
  uint8_t     cur_y[2];      /* 画布内相对行 0..GUI_WAVE_H-1 */
  uint8_t     gen_wave;      /* 0 OFF, 1 Sin, 2 Triangle, 3 Square, 4 Sawtooth */
  uint8_t     gen_freq_idx;
  gui_focus_t focus;
} gui_state_t;

/* 创建按键队列并置默认状态（调度器启动前调用，幂等） */
void GuiCtrl_Init(void);

/* KeyTask 上下文：按键入队并唤醒 LcdTask */
void GuiCtrl_PostKey(key_id_t key);

/* LcdTask 上下文：排空按键队列，返回需要重绘的 GUI_DMG_* 掩码 */
uint32_t GuiCtrl_ProcessKeys(void);

/* 只读状态与派生量 */
const gui_state_t *GuiCtrl_State(void);
uint32_t GuiCtrl_TimeDivUs(void);
uint32_t GuiCtrl_VoltDivMv(void);
uint32_t GuiCtrl_GenFreqHz(void);
const char *GuiCtrl_RunModeName(void);
const char *GuiCtrl_GenWaveName(void);

/*
 * 波形发生器挂钩：本期是空实现。
 * wave: 0 = OFF, 1 = Sin, 2 = Triangle, 3 = Square。
 * 将来 scope_gen.c 实现同名（非 weak）函数即可接管 DAC/TIM，无需改本模块接口。
 */
void ScopeGen_Apply(uint8_t wave, uint32_t freq_hz);

#endif /* GUI_CTRL_H_ */
