#ifndef GUI_H_
#define GUI_H_

#include "FreeRTOS.h"
#include "event_groups.h"

/*
 * GUI 按需重绘的“脏标记总线”：一个 FreeRTOS 事件组，每个 bit 代表一块需要重绘的内容。
 * 生产者（采集任务、按键任务等）置位；LcdTask 阻塞等待，被唤醒后按位分派到对应 widget。
 * 位域天然可扩展：后续加波形/菜单/页面只需新增一个 bit 和一个 widget，不动现有逻辑。
 */

typedef EventBits_t gui_evt_t;

#define GUI_EVT_REPAINT   ((gui_evt_t)1u << 0)   /* 整页静态层重绘：初始化/切页 */
#define GUI_EVT_DMM       ((gui_evt_t)1u << 1)   /* DMM 数值 */
#define GUI_EVT_PS        ((gui_evt_t)1u << 2)   /* 稳压电源数值 */
#define GUI_EVT_KEY       ((gui_evt_t)1u << 3)   /* 有按键事件待处理 */
#define GUI_EVT_WAVE      ((gui_evt_t)1u << 4)   /* 示波器波形刷新 */

/* 预留位：后续按需启用，无需改框架
#define GUI_EVT_PAGE      ((gui_evt_t)1u << 5)   页面切换
*/

#define GUI_EVT_ALL       (GUI_EVT_REPAINT | GUI_EVT_DMM | GUI_EVT_PS | \
                           GUI_EVT_KEY | GUI_EVT_WAVE)

/* 创建事件组（调度器启动前调用一次，幂等） */
void GUI_Init(void);

/* 任务上下文置脏 */
void GUI_SetDirty(gui_evt_t bits);

/* ISR 上下文置脏（后续按键/采集 ISR 用）。
 * 依赖 INCLUDE_xTimerPendFunctionCall=1（FreeRTOS 用定时器守护任务延迟置位），
 * 当前配置为 0，故仅在使能后才编译。 */
#if (INCLUDE_xTimerPendFunctionCall == 1)
void GUI_SetDirtyFromISR(gui_evt_t bits, BaseType_t *pxHigherPriorityTaskWoken);
#endif

/* LcdTask 阻塞等待脏位，返回并自动清除已置的位；超时返回 0 */
gui_evt_t GUI_WaitDirty(TickType_t timeout);

#endif /* GUI_H_ */
