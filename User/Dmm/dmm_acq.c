/*
 * dmm_acq.c
 *
 * DMM / 稳压电源采集：ADC1 注入组（Injected Group）。
 *
 * 资源分配（与 CubeMX 生成配置一致）：
 *   TIM2 TRGO(10Hz) 触发 ADC1 注入组，一次连续转换 4 个 Rank：
 *     JDR1 = IN8       PB0  稳压电源输出（13:1 分压 + 跟随器）
 *     JDR2 = IN9       PB1  万用表信号（前端偏置 + 分压）
 *     JDR3 = IN0       PA0  比较器触发电平电位器（示波器用，本文件只采样不处理）
 *     JDR4 = VREFINT  内部 1.2V 基准，用来反算真实 VDDA
 *   JEOC 中断里把 4 个结果存起来并唤醒任务，避免在中断里做浮点/整除。
 *
 * ADC1 规则组（CH1 + DMA1_CH1 + TIM3）属于示波器链路，由 scope_acq.c 管理，
 * 本文件不碰规则组，也不重新配置 ADC，换档只改软件换算参数。
 */

#include "FreeRTOS.h"
#include "task.h"

#include "main.h"
#include "Dmm/dmm_task.h"
#include "dmm_acq.h"

#define DMM_ACQ_STACK_WORDS      256u
#define DMM_ACQ_PRIORITY           3u

#define DMM_ADC_FULL_SCALE      4096u
#define DMM_PS_DIVIDER            13u   /* 稳压电源采样分压比：(R66+R67)/R69 + 1 */
#define DMM_SETTLE_FRAMES          3u   /* 换档后丢弃 3 帧（10Hz 下 300ms） */
#define DMM_POLL_MS               20u   /* 拨码开关扫描周期 */
#define DMM_DEBOUNCE_SAMPLES       2u   /* 连续 2 次一致才认，约 40ms */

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
 * 注意：注入组各 Rank 的采样时间由 CubeMX 固定（CH9 = 55.5 周期），
 * 与旧版规则组（每档 239.5 周期）不同，zero_mv 需要重新标定一次。
 *
 * VDDA 补偿：
 *   VDDA = VREFINT_CAL_MV * CAL / raw_ref
 *   Vin  = (raw_in - zero_raw) * VDDA / 4096 * K
 *   Vps  = raw_ps / raw_ref * VREFINT * 13（比值法，直接消掉 VDDA）
 */
#define DMM_ZERO_CAL_MV          3300   /* zero_mv 标定时的 VDDA */

/*
 * 欧姆档电路（见原理图 SW5/SW6）：
 *   +2.5V → 参考电阻 Rref → 被测电阻 Rx → AGND
 *   ADC 前端测 Rx 两端电压，经 1/2 分压 + 1V 偏置后进 PB1，故：
 *     V_rx = 2 * (V_adc - V_bias)
 *     Rx   = Rref * V_rx / (V_DRIVE - V_rx)
 * 各档 Rref：1k→200Ω，10k→2k，100k→20k，1M→200k。
 *
 * 注意：电压档的分压网络 R6+R12+R19+R22+R24+R26 = 1MΩ 在欧姆档
 * 仍并接在 DMM_INPUT–AGND 上，与被测电阻并联，测到的是 Rx∥1MΩ，
 * 必须按并联公式还原：
 *   Rx = R_meas * 1M / (1M - R_meas)
 */
#define DMM_OHM_VDRIVE_UV      2500000   /* 欧姆档激励电压 +2.5V（µV） */
#define DMM_OHM_OL_UV           200000   /* 距激励电压 200mV 以内判为开路 */
#define DMM_OHM_DIVIDER_R      1000000   /* 电压分压网络总阻值，欧姆档并联在被测电阻上 */
#define DMM_OHM_DIVIDER_MAX     990000   /* 接近分压网络阻值即认为开路 */
#define DMM_OHM_1M_MAX         1000000   /* 1M 档满量程，还原后的 Rx 超过此值判为超量程 */

#define DMM_EVT_JEOC   (1u << 0)

extern ADC_HandleTypeDef hadc1;
extern TIM_HandleTypeDef htim2;

/*
 * 每档参数：
 *   divider  —— 电压档分压比 K：Vin = (V_adc - V_bias) * K
 *   r_ref    —— 电阻档参考电阻（Ω）：Rx = Rref * V_rx / (V_drive - V_rx)
 * port/pin 为拨码开关输入脚：高电平表示选中该档，全低为 1k 档。
 */
typedef struct
{
  GPIO_TypeDef *port;      /* NULL：1k 档，不占用任何开关脚 */
  uint16_t      pin;
  uint8_t       is_voltage;
  int32_t       divider;
  int32_t       r_ref;
  int32_t       zero_mv;   /* 该档零点：输入短接时 PB1 的电压（mV） */
} dmm_range_cfg_t;

/* 顺序即优先级：多路同时为高时取靠前的档位 */
static const dmm_range_cfg_t s_ranges[DMM_RANGE_NUM] =
{
  /* 50V  */ { GPIOB, DMM_50V_Pin,  1u, 50,      0, 1009 },
  /* 10V  */ { GPIOB, DMM_10V_Pin,  1u, 10,      0, 1011 },
  /* 2V   */ { GPIOB, DMM_2V_Pin,   1u,  2,      0, 1020 },
  /* 1k   */ { NULL,  0u,           0u,  0,    200, 1020 },
  /* 10k  */ { GPIOB, DMM_10K_Pin,  0u,  0,   2000, 1020 },
  /* 100k */ { GPIOC, DMM_100K_Pin, 0u,  0,  20000, 1020 },
  /* 1M   */ { GPIOC, DMM_1M_Pin,   0u,  0, 200000, 1020 },
};

/* JEOC 中断写入、任务读取的最近一次注入组结果 */
typedef struct
{
  uint16_t ps;       /* JDR1：IN8  稳压电源 */
  uint16_t dmm;      /* JDR2：IN9  万用表 */
  uint16_t trig;     /* JDR3：IN0  触发电平（预留） */
  uint16_t vref;     /* JDR4：VREFINT */
} dmm_inj_t;

static volatile dmm_inj_t s_inj;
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

/*
 * 应用量程：只改软件换算参数，不动 ADC。
 * 模拟开关切换后 RC 网络需要建立时间，丢掉前几帧即可。
 */
static void dmm_apply_range(dmm_range_t range)
{
  s_cur_range = (uint8_t)range;
  s_settle = DMM_SETTLE_FRAMES;
}

/*
 * 用 VREFINT 反算真实 VDDA（mV）。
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
    return (int32_t)(((int64_t)raw_ps * (int64_t)DMM_VREFINT_NOMINAL_MV *
                      (int64_t)DMM_PS_DIVIDER) / (int64_t)raw_ref);
  }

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

  if (cfg->r_ref <= 0)
  {
    return 0;
  }

  /*
   * 欧姆档：Rref 与 Rx 串联在 +2.5V 激励上，ADC 测 Rx 两端电压。
   *   V_rx = 2 * uv（前端 1/2 分压已由电压档 K=2 体现，这里补上）
   *   R_meas = Rref * V_rx / (V_drive - V_rx)
   *   最后按并联还原 Rx：R_meas = Rx ∥ 1MΩ（电压分压网络）
   */
  d = uv * 2;

  if (d <= 0)
  {
    return 0;
  }

  if (d >= ((int64_t)DMM_OHM_VDRIVE_UV - (int64_t)DMM_OHM_OL_UV))
  {
    return DMM_OHM_OVERFLOW;
  }

  {
    int64_t rm = ((int64_t)cfg->r_ref * d) /
                 ((int64_t)DMM_OHM_VDRIVE_UV - d);

    /* 越接近分压网络阻值，说明被测电阻越大，已超出可测范围 */
    if ((rm <= 0) || (rm >= (int64_t)DMM_OHM_DIVIDER_MAX))
    {
      return (rm <= 0) ? 0 : DMM_OHM_OVERFLOW;
    }

    int32_t rx = (int32_t)((rm * (int64_t)DMM_OHM_DIVIDER_R) /
                           ((int64_t)DMM_OHM_DIVIDER_R - rm));

    /* 开路悬空时 ADC 漏电会让 rm 停留在 1M 以下，仅检查 rm 会显示十几 MR 噪声。
       对 1M 档直接检查还原后的 Rx，避免把超量程噪声当作有效读数。 */
    if ((range == DMM_RANGE_1M) && (rx > DMM_OHM_1M_MAX))
    {
      return DMM_OHM_OVERFLOW;
    }

    return rx;
  }
}

static void dmm_process(void)
{
  dmm_inj_t v;
  int32_t vdda_mv;
  dmm_msg_t m;

  v.ps = s_inj.ps;
  v.dmm = s_inj.dmm;
  v.trig = s_inj.trig;
  v.vref = s_inj.vref;
  (void)v.trig;                      /* 触发电平由比较器硬件使用，这里不参与换算 */

  if (s_settle > 0u)
  {
    s_settle--;
    return;
  }

  vdda_mv = dmm_vdda_mv(v.vref);
  s_vdda_mv = vdda_mv;

  m.value = dmm_convert(v.dmm, (dmm_range_t)s_cur_range, vdda_mv);
  m.ps_mv = dmm_ps_mv(v.ps, v.vref);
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
  uint8_t tries = 20u;
  HAL_StatusTypeDef st;

  (void)pvParameters;

  /*
   * 注入组：开启 JEOC 中断，等待 TIM2 TRGO 触发。
   * HAL 的 ADC 句柄是共享的，示波器可能在 EXTI 中断里正拿着锁，
   * 遇到 HAL_BUSY 就重试几次（每次 2ms），不要直接进 Error_Handler。
   */
  do
  {
    st = HAL_ADCEx_InjectedStart_IT(&hadc1);
    if (st != HAL_OK)
    {
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  } while ((st != HAL_OK) && (--tries > 0u));

  if (st != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_Base_Start(&htim2) != HAL_OK)
  {
    Error_Handler();
  }

  /* 上电直接按拨码开关的实际位置启动 */
  candidate = (uint8_t)DmmAcq_ReadHardware();
  dmm_apply_range((dmm_range_t)candidate);
  s_running = 1u;

  for (;;)
  {
    /* 10Hz 触发会按时唤醒；没数据时每 20 ms 醒来扫一次开关 */
    if (xTaskNotifyWait(0u, 0xFFFFFFFFu, &flags, pdMS_TO_TICKS(DMM_POLL_MS)) == pdPASS)
    {
      if ((flags & DMM_EVT_JEOC) != 0u)
      {
        dmm_process();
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

  /*
   * F1 必须先校准，且要在任何转换开始之前。
   * 本函数在 main() 里先于 LcdTask_Start()（scope 初始化）调用，此时 ADC1 空闲。
   */
  if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK)
  {
    Error_Handler();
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

/* 注入组转换完成（4 个 Rank 全部完成）：拷出结果并唤醒任务 */
void HAL_ADCEx_InjectedConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  BaseType_t woken = pdFALSE;

  if ((hadc->Instance == ADC1) && (s_acq_task != NULL))
  {
    s_inj.ps = (uint16_t)(hadc->Instance->JDR1 & 0x0FFFu);
    s_inj.dmm = (uint16_t)(hadc->Instance->JDR2 & 0x0FFFu);
    s_inj.trig = (uint16_t)(hadc->Instance->JDR3 & 0x0FFFu);
    s_inj.vref = (uint16_t)(hadc->Instance->JDR4 & 0x0FFFu);

    (void)xTaskNotifyFromISR(s_acq_task, DMM_EVT_JEOC, eSetBits, &woken);
    portYIELD_FROM_ISR(woken);
  }
}
