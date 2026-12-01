#ifndef GUI_SCOPE_H_
#define GUI_SCOPE_H_

#include <stdint.h>

/*
 * 示波器整页布局（320x240 横屏）。
 *
 * 画布尺寸同时作为游标坐标系：
 *   游标 x 为画布内相对列 0..GUI_WAVE_W-1
 *   游标 y 为画布内相对行 0..GUI_WAVE_H-1（0 = 画布底边）
 */

#define GUI_WAVE_W      216u
#define GUI_WAVE_H      144u

/* 局部重绘请求位：由 gui_ctrl 根据按键产生，LcdTask 交给 GuiScope_Update */
#define GUI_DMG_PANELS  (1u << 0)   /* 右侧四个面板 */
#define GUI_DMG_ZOOM    (1u << 1)   /* 时间/格、电压/格 两个框 */
#define GUI_DMG_LABELS  (1u << 2)   /* 两条游标标签 + Δ 读数 */
#define GUI_DMG_CUR_X1  (1u << 3)
#define GUI_DMG_CUR_X2  (1u << 4)
#define GUI_DMG_CUR_Y1  (1u << 5)
#define GUI_DMG_CUR_Y2  (1u << 6)

#define GUI_DMG_ALL     (GUI_DMG_PANELS | GUI_DMG_ZOOM | GUI_DMG_LABELS | \
                         GUI_DMG_CUR_X1 | GUI_DMG_CUR_X2 | GUI_DMG_CUR_Y1 | GUI_DMG_CUR_Y2)

/* 整页重绘：上电或切页时调用一次 */
void GuiScope_Repaint(void);

/* 按 damage 位局部重绘 */
void GuiScope_Update(uint32_t damage);

/* 实时波形：取采样帧并按行推送到画布（LcdTask 上下文调用） */
void GuiScope_DrawWave(void);

/* 画布左上角的 Vpp 叠加读数 */
void GuiScope_DrawMeasure(void);

/* 作废行校验和，下一次 DrawWave 整幅重画（改档位/重绘后调用） */
void GuiScope_WaveInvalidate(void);

#endif /* GUI_SCOPE_H_ */
