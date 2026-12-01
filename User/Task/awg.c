/*
 * awg.c
 *
 * TIM5 TRGO 触发 DAC，DMA2_CH3 循环把波形表送到 DAC->DHR12R1，
 * 每个 TRGO 输出一个点。点速率 = 频率 × 每周期点数。
 *
 * 电平标定（与学习板 AWG 级一致）：
 *   DAC 0~2.0V 对应输出 -2V~+2V
 *   1241 ≈ 1.0V DAC -> 0V 输出；2482 ≈ 2.0V -> +2V；0 -> -2V
 */

#include <stddef.h>

#include "main.h"
#include "awg.h"
#include "gui_ctrl.h"

extern DAC_HandleTypeDef hdac;
extern TIM_HandleTypeDef htim5;

#define AWG_TIM_CLK_HZ   1000000u    /* TIM5: 72MHz / (71 + 1) */
#define AWG_OFF_CODE        1241u    /* 1.0V DAC -> 0V 输出 */

#define AWG_MAX_SIN        5000u
#define AWG_MAX_TRI       10000u
#define AWG_MAX_SQR       50000u

/* 正弦 16 点：1241 ± 1120（约 ±0.9V DAC，输出约 ±1.8V） */
static const uint16_t s_sin16[16] =
{
  1241u, 1669u, 2041u, 2231u, 2310u, 2231u, 2041u, 1669u,
  1241u,  813u,  441u,  251u,  172u,  251u,  441u,  813u
};

/* 三角 8 点：0 ~ 2482 对称 */
static const uint16_t s_tri8[8] =
{
     0u,  620u, 1241u, 1861u, 2482u, 1861u, 1241u, 620u
};

/* 方波 2 点：±2V */
static const uint16_t s_sqr2[2] = { 2482u, 0u };

static const uint16_t *s_tab;
static uint16_t s_len;
static uint8_t  s_wave;
static uint32_t s_freq = 1000u;

static uint32_t awg_max_freq(uint8_t wave)
{
  switch (wave)
  {
    case 1u: return AWG_MAX_SIN;
    case 2u: return AWG_MAX_TRI;
    case 3u: return AWG_MAX_SQR;
    default: return AWG_MAX_SQR;
  }
}

/* 按“频率 × 点数”反算 TIM5 的 ARR（PSC 固定 71） */
static void awg_timer_set(uint32_t freq, uint32_t points)
{
  uint64_t need;
  uint64_t cnt;
  uint32_t arr;

  if ((freq == 0u) || (points == 0u))
  {
    return;
  }

  need = (uint64_t)freq * (uint64_t)points;      /* 点/秒 */
  if (need >= (uint64_t)AWG_TIM_CLK_HZ)
  {
    need = (uint64_t)AWG_TIM_CLK_HZ;
  }

  cnt = (uint64_t)AWG_TIM_CLK_HZ / need;
  if (cnt < 2ull)
  {
    cnt = 2ull;
  }

  arr = (uint32_t)cnt - 1u;
  if (arr > 65535u)
  {
    arr = 65535u;
  }

  TIM5->ARR = (uint16_t)arr;
  TIM5->EGR = TIM_EGR_UG;
}

/* 关闭输出：停时基与 DMA，把 DAC 恢复到 0V（无触发，写 DHR 立即生效） */
static void awg_off(void)
{
  (void)HAL_TIM_Base_Stop(&htim5);
  (void)HAL_DAC_Stop_DMA(&hdac, DAC_CHANNEL_1);

  DAC->CR &= ~DAC_CR_TEN1;
  DAC->DHR12R1 = AWG_OFF_CODE;
  DAC->CR |= DAC_CR_EN1;
}

/* 按当前 s_wave / s_freq 重新装载 DMA 并启动 */
static void awg_apply(void)
{
  (void)HAL_TIM_Base_Stop(&htim5);
  (void)HAL_DAC_Stop_DMA(&hdac, DAC_CHANNEL_1);

  if ((s_wave == 0u) || (s_tab == NULL) || (s_len == 0u))
  {
    awg_off();
    return;
  }

  awg_timer_set(s_freq, (uint32_t)s_len);

  /* 触发源 TSEL1 已由 CubeMX 配成 T5_TRGO，这里只把 TEN1 重新打开 */
  DAC->CR |= DAC_CR_TEN1;

  if (HAL_DAC_Start_DMA(&hdac, DAC_CHANNEL_1, (const uint32_t *)s_tab,
                        (uint32_t)s_len, DAC_ALIGN_12B_R) != HAL_OK)
  {
    awg_off();
    return;
  }

  TIM5->CNT = 0u;
  (void)HAL_TIM_Base_Start(&htim5);
}

void Awg_Init(void)
{
  s_wave = 0u;
  s_tab = NULL;
  s_len = 0u;
  s_freq = 1000u;

  awg_off();
}

void Awg_SetFreq(uint32_t hz)
{
  uint32_t maxf = awg_max_freq(s_wave);

  if (hz < 1u)
  {
    hz = 1u;
  }
  if (hz > maxf)
  {
    hz = maxf;
  }
  s_freq = hz;

  if ((s_wave != 0u) && (s_len != 0u))
  {
    awg_timer_set(s_freq, (uint32_t)s_len);
  }
}

void Awg_SetWave(uint8_t wave)
{
  if (wave > 3u)
  {
    wave = 0u;
  }

  s_wave = wave;

  if (wave == 0u)
  {
    s_tab = NULL;
    s_len = 0u;
    awg_off();
    return;
  }

  switch (wave)
  {
    case 1u:
      s_tab = s_sin16;
      s_len = (uint16_t)(sizeof(s_sin16) / sizeof(s_sin16[0]));
      break;
    case 2u:
      s_tab = s_tri8;
      s_len = (uint16_t)(sizeof(s_tri8) / sizeof(s_tri8[0]));
      break;
    default:
      s_tab = s_sqr2;
      s_len = 2u;
      break;
  }

  if (s_freq > awg_max_freq(wave))
  {
    s_freq = awg_max_freq(wave);
  }

  awg_apply();
}

/* 覆盖 gui_ctrl.c 中的 __weak 版本：按键改波形/频率时直接生效 */
void ScopeGen_Apply(uint8_t wave, uint32_t freq_hz)
{
  if (wave == 0u)
  {
    Awg_SetWave(0u);
    return;
  }

  Awg_SetWave(wave);
  Awg_SetFreq(freq_hz);
}
