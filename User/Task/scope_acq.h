#ifndef SCOPE_ACQ_H_
#define SCOPE_ACQ_H_

#include <stdint.h>

/*
 * 示波器采样前端：ADC1 规则组 + TIM3 TRGO + DMA1_CH1 + EXTI3 触发。
 *
 * 资源说明（与 CubeMX 生成配置一致）：
 *   PA1  = ADC1_IN1   示波器模拟输入（前端 ±2V，经 0.5 增益 + 偏置）
 *   PA3  = EXTI3      比较器输出（OSC_TRIG），上升沿作为触发
 *   TIM3 TRGO         规则组外部触发，ARR 决定采样率
 *   DMA1_CH1          Normal 模式，一次搬运 s_points 个半字
 *   ADC1 注入组（TIM2）属于 DMM 链路，本模块不重新配置 ADC。
 *
 * 触发流程：
 *   1. 任务/初始化阶段布防（s_armed = 1）；
 *   2. PA3 上升沿进 EXTI 回调，在中断里直接启动一次 DMA 采集，
 *      保证帧首点尽可能贴近触发沿；
 *   3. DMA 搬满一帧后置 raw_ready，由 ScopeAcq_Poll() 在任务上下文
 *      做 1024 → 216 列的 min/max 压缩；
 *   4. 处理完延迟 10ms 重新布防，Auto 模式 100ms 无触发则强制采一帧。
 *
 * TIM3 一直自由运行，采集之间只是不启动 DMA，因此不会打断 ADC 的注入组。
 */

#define SCOPE_COL_NUM       216u    /* 画布列数，与 GUI_WAVE_W 一致 */
#define SCOPE_POINTS_MAX   1024u    /* 单帧最大点数（DMA 缓冲长度） */

typedef struct
{
  uint16_t ymin[SCOPE_COL_NUM];   /* 每列最小码值 */
  uint16_t ymax[SCOPE_COL_NUM];   /* 每列最大码值 */
  uint32_t fs_milli_hz;           /* 采样率，单位 0.001Hz */
  uint16_t vpp_code;              /* 整帧峰峰值（ADC 码） */
  uint8_t  valid;                 /* 1 = 本帧数据可用 */
  uint8_t  triggered;             /* 1 = 本帧由 EXTI 触发；0 = Auto 强制采集 */
} scope_frame_t;

/* 计算 TIM3 时基、复位状态（调度器启动前调用） */
void ScopeAcq_Init(void);

/* 设置时基（微秒/格）。窗口 = 9 格，采样率上限 500ksps */
void ScopeAcq_SetTimebase(uint32_t us_per_div);

void ScopeAcq_Start(void);
void ScopeAcq_Stop(void);

/* Auto 模式：无触发时显示滚动数据 */
void ScopeAcq_SetAuto(uint8_t on);

uint8_t ScopeAcq_IsRunning(void);

/* ScopeTask 周期调用：处理完成帧、重新布防、Auto 强制触发。
 * 返回 1 表示产生了新的一帧 */
uint8_t ScopeAcq_Poll(void);

/* 任务上下文调用，拷出最近一帧；返回 0 表示数据不足 */
uint8_t ScopeAcq_GetFrame(scope_frame_t *out);

/* 当前 VDDA（mV），复用 DMM 的 VREFINT 反算结果 */
uint16_t ScopeAcq_VddaMv(void);

#endif /* SCOPE_ACQ_H_ */
