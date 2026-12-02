/*
 * scope_acq.c
 *
 * 示波器采样：TIM3 TRGO 定时触发 ADC1 规则组（IN1），DMA1_CH1 搬运一帧。
 *
 * 采样率与画布的关系：
 *   画布 216 列 = 9 个横向格，窗口时长 = 9 × 时基；
 *   单帧点数 n = 窗口 × 采样率上限，限制在 2..1024；
 *   fs = n / 窗口（上限 500ksps），TIM3 的 PSC/ARR 由此反算。
 *
 * 为什么不停 ADC：
 *   ADC1 的注入组（DMM，TIM2 触发）与规则组（示波器，TIM3 触发）共用同一个 ADC。
 *   采集之间只停 DMA、不停 ADC/TIM3，就不会打断 DMM 的注入转换。
 */

#include <stddef.h>
#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "scope_acq.h"
#include "Dmm/dmm_acq.h"

extern ADC_HandleTypeDef hadc1;
extern DMA_HandleTypeDef hdma_adc1;
extern TIM_HandleTypeDef htim3;

#define SCOPE_DIV_X              9u          /* 横向 9 格 */
#define SCOPE_FS_MAX_HZ      500000u         /* ADC1 12MHz 下留足余量 */
#define SCOPE_TIMER_CLK_HZ 72000000u         /* TIM3 计数时钟 */
#define SCOPE_REARM_MS           10u         /* 一帧处理完后延迟重新布防 */
#define SCOPE_AUTO_MS           100u         /* Auto 模式无触发强制采集间隔 */
#define SCOPE_DEFAULT_US_DIV   5000u         /* 默认 5ms/格 */

static uint16_t s_buf[SCOPE_POINTS_MAX];
static scope_frame_t s_frame;

static volatile uint8_t  s_busy;        /* DMA 正在搬运 */
static volatile uint8_t  s_raw_ready;   /* 一帧已搬满，等任务处理 */
static volatile uint8_t  s_triggered;   /* 本帧是否由 EXTI 触发 */
static volatile uint8_t  s_armed;       /* 允许 EXTI 触发 */
static volatile uint8_t  s_running;

static uint32_t s_points = SCOPE_COL_NUM;
static uint32_t s_fs_milli_hz = 1000000u;
static uint32_t s_last_frame_tick;
static uint32_t s_last_trig_tick;
static uint8_t  s_auto = 1u;

/* -------------------------------------------------------------------------- */
/* 时基                                                                       */
/* -------------------------------------------------------------------------- */

static void scope_apply_timebase(uint32_t us_per_div)
{
  uint64_t window_us;
  uint64_t n;
  uint64_t period;
  uint32_t psc = 0u;
  uint32_t arr;

  if (us_per_div == 0u)
  {
    us_per_div = 10u;
  }

  window_us = (uint64_t)SCOPE_DIV_X * (uint64_t)us_per_div;

  /* 每列最多 1024 点，也不能少于 2 点（DMA 长度至少 2） */
  n = (window_us * (uint64_t)SCOPE_FS_MAX_HZ + 500000ull) / 1000000ull;
  if (n > (uint64_t)SCOPE_POINTS_MAX)
  {
    n = (uint64_t)SCOPE_POINTS_MAX;
  }
  if (n < 2ull)
  {
    n = 2ull;
  }

  s_points = (uint32_t)n;
  s_fs_milli_hz = (uint32_t)((n * 1000000000ull) / window_us);

  /* 每个采样点对应的 72MHz 计数：72e6 × (window_us / 1e6) / n，
   * 注意 window_us 是微秒，必须除以 1e6 换算成秒 */
  period = ((uint64_t)SCOPE_TIMER_CLK_HZ * window_us) / ((uint64_t)n * 1000000ull);
  if (period < 2ull)
  {
    period = 2ull;
  }

  /* 16 位 PSC/ARR：直接算出分频值。
   * 旧写法用 while 逐次加 psc，慢时基下要循环几十万次（64 位除法），
   * 会把 LcdTask 卡住好几秒，表现为按键全部失灵。 */
  if (period > 65536ull)
  {
    psc = (uint32_t)((period - 1ull) / 65536ull);
    if (psc > 65535u)
    {
      psc = 65535u;
    }
  }
  arr = (uint32_t)(period / ((uint64_t)psc + 1ull));
  if (arr < 2u)
  {
    arr = 2u;
  }
  if (arr > 65536u)
  {
    arr = 65536u;
  }

  TIM3->PSC = (uint16_t)psc;
  TIM3->ARR = (uint16_t)(arr - 1u);
  TIM3->EGR = TIM_EGR_UG;     /* 立即装载新 PSC/ARR，并把计数器清零 */
}

/* -------------------------------------------------------------------------- */
/* 采集                                                                       */
/* -------------------------------------------------------------------------- */

/* 启动一次 DMA 采集；triggered 标记本帧来源（1 = EXTI，0 = Auto 强制） */
static void scope_capture(uint8_t triggered)
{
  if ((s_running == 0u) || (s_busy != 0u) || (s_raw_ready != 0u))
  {
    return;
  }

  /*
   * 帧与帧之间 TIM3 不跑，触发沿到来时才从 0 开始计数。
   * 这样每帧第一个采样点与触发沿的时间差固定（= 1 个采样周期），
   * 不会因为“ADC 自由运行 + 随机等到下一个 EOC”造成相位抖动。
   */
  (void)HAL_TIM_Base_Stop(&htim3);
  TIM3->CNT = 0u;

  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)s_buf, s_points) == HAL_OK)
  {
    s_busy = 1u;
    s_triggered = triggered;
    (void)HAL_TIM_Base_Start(&htim3);
  }
}

/* DMA 搬满一帧：只置标志，压缩换算放到任务里做 */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    s_busy = 0u;
    s_raw_ready = 1u;
  }
}

/* PA3 上升沿：中断里直接启动采集，帧首点最贴近触发沿 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin != OSC_TRIG_Pin)
  {
    return;
  }
  if ((s_armed == 0u) || (s_running == 0u))
  {
    return;
  }

  s_armed = 0u;
  s_last_trig_tick = HAL_GetTick();
  scope_capture(1u);
}

/* 一帧原始点 → 216 列的 min/max，并统计整帧峰峰值 */
static void scope_build_frame(void)
{
  uint32_t x;
  uint32_t n = s_points;
  uint16_t lo_all = 0xFFFFu;
  uint16_t hi_all = 0u;

  if (n < SCOPE_COL_NUM)
  {
    /*
     * 点数少于列数（快速时基）：相邻采样点之间线性插值。
     * 旧做法是每个采样点直接占满多列，画出来就是一级一级的台阶。
     */
    for (x = 0u; x < SCOPE_COL_NUM; x++)
    {
      uint32_t pos = ((uint32_t)x * (n - 1u) * 256u) / (SCOPE_COL_NUM - 1u);
      uint32_t i0 = pos >> 8;
      uint32_t frac = pos & 0xFFu;
      uint32_t i1 = (i0 + 1u < n) ? (i0 + 1u) : i0;
      uint16_t v = (uint16_t)((((uint32_t)s_buf[i0] * (256u - frac)) +
                               ((uint32_t)s_buf[i1] * frac)) >> 8);

      s_frame.ymin[x] = v;
      s_frame.ymax[x] = v;

      if (v < lo_all)
      {
        lo_all = v;
      }
      if (v > hi_all)
      {
        hi_all = v;
      }
    }
  }
  else
  {
    /* 每列覆盖多个采样点：取 min/max 画包络 */
    for (x = 0u; x < SCOPE_COL_NUM; x++)
    {
      uint32_t i0 = (x * n) / SCOPE_COL_NUM;
      uint32_t i1 = ((x + 1u) * n) / SCOPE_COL_NUM;
      uint16_t lo = 0xFFFFu;
      uint16_t hi = 0u;
      uint32_t i;

      if (i1 <= i0)
      {
        i1 = i0 + 1u;
      }
      if (i1 > n)
      {
        i1 = n;
      }

      for (i = i0; i < i1; i++)
      {
        uint16_t v = s_buf[i];

        if (v < lo)
        {
          lo = v;
        }
        if (v > hi)
        {
          hi = v;
        }
      }

      s_frame.ymin[x] = lo;
      s_frame.ymax[x] = hi;

      if (lo < lo_all)
      {
        lo_all = lo;
      }
      if (hi > hi_all)
      {
        hi_all = hi;
      }
    }
  }

  s_frame.vpp_code = (uint16_t)(hi_all - lo_all);
  s_frame.fs_milli_hz = s_fs_milli_hz;
  s_frame.triggered = s_triggered;
  s_frame.valid = 1u;
}

/* -------------------------------------------------------------------------- */
/* 对外接口                                                                   */
/* -------------------------------------------------------------------------- */

void ScopeAcq_Init(void)
{
  s_busy = 0u;
  s_raw_ready = 0u;
  s_triggered = 0u;
  s_armed = 0u;
  s_running = 0u;
  s_auto = 1u;
  s_last_frame_tick = 0u;
  s_last_trig_tick = 0u;

  memset(&s_frame, 0, sizeof(s_frame));
  s_frame.fs_milli_hz = 1000000u;

  scope_apply_timebase(SCOPE_DEFAULT_US_DIV);
}

void ScopeAcq_SetTimebase(uint32_t us_per_div)
{
  /* 还在搬数就中止，避免旧长度写进新缓冲 */
  if (s_busy != 0u)
  {
    (void)HAL_DMA_Abort(&hdma_adc1);
    s_busy = 0u;
  }

  s_raw_ready = 0u;
  s_frame.valid = 0u;

  scope_apply_timebase(us_per_div);
}

void ScopeAcq_Start(void)
{
  if (s_running != 0u)
  {
    return;
  }

  s_busy = 0u;
  s_raw_ready = 0u;
  s_triggered = 0u;
  s_armed = 1u;
  s_running = 1u;
  s_last_frame_tick = HAL_GetTick();
  s_last_trig_tick = HAL_GetTick();

  /* TIM3 由 scope_capture() 在每次采集时启动，这里不提前开 */
}

void ScopeAcq_Stop(void)
{
  s_running = 0u;
  s_armed = 0u;

  /* 只中止 DMA 和触发源，不关 ADC，避免打断 DMM 注入组 */
  if (s_busy != 0u)
  {
    (void)HAL_DMA_Abort(&hdma_adc1);
    s_busy = 0u;
  }

  (void)HAL_TIM_Base_Stop(&htim3);
}

void ScopeAcq_SetAuto(uint8_t on)
{
  s_auto = (on != 0u) ? 1u : 0u;
}

uint8_t ScopeAcq_IsRunning(void)
{
  return s_running;
}

uint8_t ScopeAcq_Poll(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t produced = 0u;

  if (s_raw_ready != 0u)
  {
    /* 本帧已满，先把触发源停下，避免帧之间继续转换 */
    (void)HAL_TIM_Base_Stop(&htim3);

    taskENTER_CRITICAL();
    scope_build_frame();
    s_raw_ready = 0u;
    taskEXIT_CRITICAL();

    s_last_frame_tick = now;
    produced = 1u;
  }

  if (s_running == 0u)
  {
    return produced;
  }

  /* 一帧处理完并延迟 10ms 再布防，避免同一次边沿连续触发 */
  if ((s_armed == 0u) && (s_busy == 0u) && (s_raw_ready == 0u) &&
      ((now - s_last_frame_tick) >= SCOPE_REARM_MS))
  {
    s_armed = 1u;
  }

  /* Auto：长时间没有触发就强制采一帧，无信号时显示滚动波形 */
  if ((s_auto != 0u) && (s_armed != 0u) && (s_busy == 0u) && (s_raw_ready == 0u) &&
      ((now - s_last_trig_tick) >= SCOPE_AUTO_MS))
  {
    s_last_trig_tick = now;
    scope_capture(0u);
  }

  return produced;
}

uint8_t ScopeAcq_GetFrame(scope_frame_t *out)
{
  if (out == NULL)
  {
    return 0u;
  }

  taskENTER_CRITICAL();
  *out = s_frame;
  taskEXIT_CRITICAL();

  return s_frame.valid;
}

uint16_t ScopeAcq_VddaMv(void)
{
  int32_t mv = DmmAcq_GetVddaMv();

  if (mv < 1000)
  {
    mv = 3300;
  }
  if (mv > 3600)
  {
    mv = 3600;
  }
  return (uint16_t)mv;
}
