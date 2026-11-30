#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "dmm_task.h"
#include "dmm_acq.h"

#define DMM_ACQ_STACK_WORDS      256u
#define DMM_ACQ_PRIORITY           3u

#define DMM_DMA_LEN              384u   /* 128 次触发 × 3 通道；半缓冲 = 64 次触发 = 64 ms */
#define DMM_HALF_LEN             (DMM_DMA_LEN / 2u)
#define DMM_CH_PER_TRIG            3u   /* Rank1=IN9, Rank2=VREFINT, Rank3=IN8 */
#define DMM_ADC_FULL_SCALE      4096u
#define DMM_PS_DIVIDER            13u   /* 稳压电源采样分压比：(R66+R67)/R69 + 1 */
#define DMM_SETTLE_HALVES          2u   /* 切档后丢弃 2 个半缓冲 = 128 ms */
#define DMM_POLL_MS               20u   /* 拨码开关扫描周期 */
#define DMM_DEBOUNCE_SAMPLES       2u   /* 连续 2 次一致才认，约 40 ms */
#define DMM_RANGE_SETTLE_MS        5u   /* 模拟开关与 RC 建立时间 */

/* VREFINT：F103 的出厂校准值地址与校准条件 */
#define DMM_VREFINT_CAL_ADDR     ((const uint16_t *)0x1FFFF7BA)
#define DMM_VREFINT_CAL_MV       3300   /* 校准条件：VDDA = 3.3 V */
#define DMM_VREFINT_NOMINAL_MV   1200   /* 校准值无效时的标称值 */
#define DMM_VDDA_DEFAULT_MV      3300

/*
 * 前端模型（实测推导）：
 *   V_adc = V_bias + Vin / K
 * 即 ADC 引脚上有一个固定偏置，输入信号按分压比 K 叠加在偏置之上。
 * 所以换算必须先减零点再乘分压比：
 *   Vin = (V_adc - V_bias) * K
 *
 * 零点偏移随档位不同（高阻分压档受 ADC 输入漏电流影响更大），因此每档单独标定：
 *   1. zero_mv    ：输入短接到 GND 时，万用表实测 PB1 的电压（逐档）；
 *   2. divider    ：接已知电压后按显示值微调。
 *
 * VDDA 补偿：
 *   ADC1 规则组为 3 个 Rank —— Rank1 = IN9（DMM 信号），Rank2 = VREFINT（内部 1.2V 基准），
 *   Rank3 = IN8（稳压电源输出电压，经 13:1 分压 + 跟随器）。
 *   DMA 缓冲区按 [IN9, VREFINT, IN8, ...] 成组交错，dmm_process() 必须按 3 元组解析。
 *   每半缓冲用 VREFINT 平均值反算真实 VDDA，替代固定 3.3V 参与换算：
 *     VDDA = VREFINT_CAL_MV * CAL / raw_ref
 *     Vin  = (raw_in - zero_raw) * VDDA / 4096 * K
 *     Vps  = raw_in8 * VDDA / 4096 * 13
 *   前端偏置视为比例型（由 3.3V 分压），其 ADC 码值不随 VDDA 变化，
 *   所以 zero_raw 仍按标定时的 DMM_ZERO_CAL_MV 换算。
 */
#define DMM_ZERO_CAL_MV          3300   /* zero_mv 标定时的 VDDA */

#define DMM_EVT_HALF   (1u << 0)
#define DMM_EVT_FULL   (1u << 1)

extern ADC_HandleTypeDef hadc1;
extern TIM_HandleTypeDef htim3;

/*
 * 每档参数：
 *   divider  —— 电压档分压比 K：Vin = (V_adc - V_bias) * K
 *   i_ua     —— 电阻档恒流激励电流（µA）：R = U / I，1µV / 1µA = 1Ω
 * port/pin 为拨码开关输入脚：高电平表示选中该档，全低为 1k 档。
 */
typedef struct
{
  GPIO_TypeDef *port;      /* NULL：1k 档，不占用任何开关脚 */
  uint16_t      pin;
  uint8_t       is_voltage;
  int32_t       divider;
  int32_t       i_ua;
  int32_t       zero_mv;   /* 该档零点：输入短接时 PB1 的电压（mV） */
  uint32_t      samp_time;
} dmm_range_cfg_t;

/* 顺序即优先级：多路同时为高时取靠前的档位 */
static const dmm_range_cfg_t s_ranges[DMM_RANGE_NUM] =
{
  /* 50V  */ { GPIOB, DMM_50V_Pin,  1u, 50, 0,   1009, ADC_SAMPLETIME_239CYCLES_5 },
  /* 10V  */ { GPIOB, DMM_10V_Pin,  1u, 10, 0,   1011, ADC_SAMPLETIME_239CYCLES_5 },
  /* 2V   */ { GPIOB, DMM_2V_Pin,   1u,  2, 0,   1020, ADC_SAMPLETIME_239CYCLES_5 },
  /* 1k   */ { NULL,  0u,           0u,  0, 1000, 1020, ADC_SAMPLETIME_239CYCLES_5 },
  /* 10k  */ { GPIOB, DMM_10K_Pin,  0u,  0,  100, 1020, ADC_SAMPLETIME_239CYCLES_5 },
  /* 100k */ { GPIOC, DMM_100K_Pin, 0u,  0,   10, 1020, ADC_SAMPLETIME_239CYCLES_5 },
  /* 1M   */ { GPIOC, DMM_1M_Pin,   0u,  0,    1, 1020, ADC_SAMPLETIME_239CYCLES_5 },
};

static uint16_t s_adc_buf[DMM_DMA_LEN];
static TaskHandle_t s_acq_task = NULL;
static volatile uint8_t s_cur_range = (uint8_t)DMM_RANGE_1K;
static volatile uint8_t s_settle;
static volatile uint8_t s_running;
static volatile int32_t s_vdda_mv = DMM_VDDA_DEFAULT_MV;   /* 最近一次反算的 VDDA */

/* 读拨码开关：哪一路为高就是哪一档，全低为 1k */
dmm_range_t DmmAcq_ReadHardware(void)
{
  uint32_t i;

  for (i = 0u; i < (uint32_t)DMM_RANGE_NUM; i++)
  {
    if (s_ranges[i].port == NULL)
    {
      continue;
    }
    if (HAL_GPIO_ReadPin(s_ranges[i].port, s_ranges[i].pin) == GPIO_PIN_SET)
    {
      return (dmm_range_t)i;
    }
  }

  return DMM_RANGE_1K;
}

/* 应用量程：只重配采样时间并重启采集，不驱动任何 GPIO */
static void dmm_apply_range(dmm_range_t range)
{
  ADC_ChannelConfTypeDef ch = {0};
  const dmm_range_cfg_t *cfg = &s_ranges[range];
  HAL_StatusTypeDef st;
  uint32_t dummy;

  s_running = 0u;

  /* 先停时基再停 DMA，避免停机期间还有触发 */
  (void)HAL_TIM_Base_Stop(&htim3);
  (void)HAL_ADC_Stop_DMA(&hadc1);

  /* 等外部模拟开关和 RC 网络稳定 */
  vTaskDelay(pdMS_TO_TICKS(DMM_RANGE_SETTLE_MS));

  ch.Channel = ADC_CHANNEL_9;
  ch.Rank = ADC_REGULAR_RANK_1;
  ch.SamplingTime = cfg->samp_time;
  (void)HAL_ADC_ConfigChannel(&hadc1, &ch);

  s_settle = DMM_SETTLE_HALVES;
  st = HAL_ADC_Start_DMA(&hadc1, (uint32_t *)s_adc_buf, DMM_DMA_LEN);
  if (st == HAL_OK)
  {
    st = HAL_TIM_Base_Start(&htim3);
  }

  s_cur_range = (uint8_t)range;
  s_running = (st == HAL_OK) ? 1u : 0u;

  /* 丢掉重启前残留的 DMA 通知 */
  (void)xTaskNotifyWait(0u, 0xFFFFFFFFu, &dummy, 0u);
}

/*
 * 用 VREFINT 平均值反算真实 VDDA（mV）。
 * raw_ref 异常（越界）时回退固定 3.3V，避免除零与明显错值。
 */
static int32_t dmm_vdda_mv(uint32_t raw_ref)
{
  uint16_t cal = *DMM_VREFINT_CAL_ADDR;

  if ((raw_ref < 100u) || (raw_ref > 4000u))
  {
    return DMM_VDDA_DEFAULT_MV;
  }

  if ((cal == 0u) || (cal == 0xFFFFu))
  {
    return ((int32_t)DMM_VREFINT_NOMINAL_MV * (int32_t)DMM_ADC_FULL_SCALE) / (int32_t)raw_ref;
  }

  return ((int32_t)DMM_VREFINT_CAL_MV * (int32_t)cal) / (int32_t)raw_ref;
}

/*
 * 稳压电源输出电压（mV）。
 * 用比值法直接消掉 VDDA：Pwr 与 VREFINT 在同一触发组内同时采样，
 *   Vout = raw_ps / raw_ref × VREFINT × 13
 * 比“先算 VDDA 再乘”少一次整数截断，且对 3.3V 轨的漂移完全免疫。
 */
static int32_t dmm_ps_mv(uint32_t raw_ps, uint32_t raw_ref)
{
  uint16_t cal = *DMM_VREFINT_CAL_ADDR;

  if ((raw_ref < 100u) || (raw_ref > 4000u))
  {
    return 0;
  }

  if ((cal == 0u) || (cal == 0xFFFFu))
  {
    /* 无出厂校准：按标称 1.2V 的比值换算 */
    return (int32_t)(((int64_t)raw_ps * (int64_t)DMM_VREFINT_NOMINAL_MV *
                      (int64_t)DMM_PS_DIVIDER) / (int64_t)raw_ref);
  }

  /* 出厂校准：Vout = 13 × 3300mV × CAL / raw_ref × raw_ps / 4096 */
  return (int32_t)(((int64_t)DMM_PS_DIVIDER * (int64_t)DMM_VREFINT_CAL_MV * (int64_t)cal *
                    (int64_t)raw_ps) /
                   ((int64_t)DMM_ADC_FULL_SCALE * (int64_t)raw_ref));
}

/*
 * 码值 → 输入电压（µV），已扣除前端偏置并使用实测 VDDA。
 *   V_adc = raw * VDDA / 4096
 *   Vin   = (V_adc - V_bias) * K = (raw - zero_raw) * VDDA / 4096 * K
 */
static int32_t dmm_convert(uint32_t raw, dmm_range_t range, int32_t vdda_mv)
{
  const dmm_range_cfg_t *cfg = &s_ranges[range];
  int32_t zero_raw = (cfg->zero_mv * (int32_t)DMM_ADC_FULL_SCALE) / (int32_t)DMM_ZERO_CAL_MV;
  int64_t d = (int64_t)raw - (int64_t)zero_raw;
  int64_t uv = (d * (int64_t)vdda_mv * 1000) / (int64_t)DMM_ADC_FULL_SCALE;

  if (cfg->is_voltage != 0u)
  {
    int64_t vin = uv * (int64_t)cfg->divider;
    if (vin > 2147483647LL)
    {
      vin = 2147483647LL;
    }
    if (vin < -2147483647LL)
    {
      vin = -2147483647LL;
    }
    return (int32_t)vin;
  }

  if (cfg->i_ua <= 0)
  {
    return 0;
  }

  /* R = U / I：µV / µA = Ω */
  d = uv / (int64_t)cfg->i_ua;
  if (d < 0)
  {
    d = 0;
  }
  return (int32_t)d;
}

static void dmm_process(const uint16_t *buf, uint32_t len)
{
  uint32_t i;
  uint32_t n = len / DMM_CH_PER_TRIG;
  uint32_t sum_in = 0u;
  uint32_t sum_ref = 0u;
  uint32_t sum_ps = 0u;
  uint32_t raw_in;
  uint32_t raw_ref;
  uint32_t raw_ps;
  int32_t vdda_mv;
  dmm_msg_t m;

  if (n == 0u)
  {
    return;
  }

  /* DMA 数据按触发成组交错：[IN9, VREFINT, IN8] */
  for (i = 0u; i < n; i++)
  {
    sum_in  += buf[3u * i];
    sum_ref += buf[3u * i + 1u];
    sum_ps  += buf[3u * i + 2u];
  }
  raw_in  = sum_in / n;
  raw_ref = sum_ref / n;
  raw_ps  = sum_ps / n;

  if (s_settle > 0u)
  {
    s_settle--;
    return;
  }

  vdda_mv = dmm_vdda_mv(raw_ref);
  s_vdda_mv = vdda_mv;

  m.value = dmm_convert(raw_in, (dmm_range_t)s_cur_range, vdda_mv);
  m.ps_mv = dmm_ps_mv(raw_ps, raw_ref);
  m.range_idx = s_cur_range;
  m.valid = s_running;
  m.ps_valid = s_running;
  m.reserved = 0u;
  (void)Dmm_Post(&m);
}

/* 拨码开关去抖：连续 DMM_DEBOUNCE_SAMPLES 次读到同一档才切换 */
static void dmm_poll_range(uint8_t *candidate, uint8_t *count)
{
  uint8_t now = (uint8_t)DmmAcq_ReadHardware();

  if (now == s_cur_range)
  {
    *candidate = now;
    *count = 0u;
    return;
  }

  if (now == *candidate)
  {
    if (*count < 0xFFu)
    {
      (*count)++;
    }
  }
  else
  {
    *candidate = now;
    *count = 1u;
  }

  if (*count >= DMM_DEBOUNCE_SAMPLES)
  {
    *count = 0u;
    dmm_apply_range((dmm_range_t)now);
  }
}

static void dmm_acq_task(void *pvParameters)
{
  uint32_t flags;
  uint8_t candidate = 0u;
  uint8_t count = 0u;

  (void)pvParameters;

  /* F1 必须先校准，且要在启动转换之前 */
  if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /* 上电直接按拨码开关的实际位置启动 */
  candidate = (uint8_t)DmmAcq_ReadHardware();
  dmm_apply_range((dmm_range_t)candidate);

  for (;;)
  {
    /* DMA 半满/全满会立刻唤醒；没数据时每 20 ms 醒来扫一次开关 */
    if (xTaskNotifyWait(0u, 0xFFFFFFFFu, &flags, pdMS_TO_TICKS(DMM_POLL_MS)) == pdPASS)
    {
      if ((flags & DMM_EVT_HALF) != 0u)
      {
        dmm_process(&s_adc_buf[0], DMM_HALF_LEN);
      }
      if ((flags & DMM_EVT_FULL) != 0u)
      {
        dmm_process(&s_adc_buf[DMM_HALF_LEN], DMM_HALF_LEN);
      }
    }

    dmm_poll_range(&candidate, &count);
  }
}

void DmmAcq_Start(void)
{
  if (s_acq_task != NULL)
  {
    return;
  }

  if (xTaskCreate(dmm_acq_task, "DmmAcq", DMM_ACQ_STACK_WORDS, NULL,
                  DMM_ACQ_PRIORITY, &s_acq_task) != pdPASS)
  {
    Error_Handler();
  }
}

dmm_range_t DmmAcq_CurrentRange(void)
{
  return (dmm_range_t)s_cur_range;
}

int32_t DmmAcq_GetVddaMv(void)
{
  return s_vdda_mv;
}

/* DMA 半满：缓冲区前半是完整数据 */
void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc)
{
  BaseType_t woken = pdFALSE;

  if ((hadc->Instance == ADC1) && (s_acq_task != NULL))
  {
    (void)xTaskNotifyFromISR(s_acq_task, DMM_EVT_HALF, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
  }
}

/* DMA 全满：缓冲区后半是完整数据 */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  BaseType_t woken = pdFALSE;

  if ((hadc->Instance == ADC1) && (s_acq_task != NULL))
  {
    (void)xTaskNotifyFromISR(s_acq_task, DMM_EVT_FULL, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
  }
}
