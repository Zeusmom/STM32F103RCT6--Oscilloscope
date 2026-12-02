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
#include "GUI/gui_ctrl.h"

extern DAC_HandleTypeDef hdac;
extern TIM_HandleTypeDef htim5;

#define AWG_TIM_CLK_HZ  72000000u   /* TIM5 计数时钟（APB1 定时器时钟），PSC 运行时算 */
#define AWG_OFF_CODE        1241u    /* 1.0V DAC -> 0V 输出 */

#define AWG_MAX_SIN        5000u
#define AWG_MAX_TRI       10000u
#define AWG_MAX_SQR       50000u
#define AWG_MAX_SAW       10000u

/*
 * 正弦 128 点：1241 ± 1069（约 ±0.86V DAC，输出约 ±1.7V）。
 * 旧版只有 16 点，每个点保持一个采样周期，示波器拉近时能看到明显台阶；
 * 128 点后 1kHz 正弦每级仅 7.8µs，正常时基下已经看不出阶梯。
 */
static const uint16_t s_sin128[128] =
{
  1241u, 1293u, 1346u, 1398u, 1450u, 1501u, 1551u, 1601u,
  1650u, 1698u, 1745u, 1791u, 1835u, 1878u, 1919u, 1959u,
  1997u, 2033u, 2067u, 2100u, 2130u, 2158u, 2184u, 2207u,
  2229u, 2248u, 2264u, 2278u, 2289u, 2298u, 2305u, 2309u,
  2310u, 2309u, 2305u, 2298u, 2289u, 2278u, 2264u, 2248u,
  2229u, 2207u, 2184u, 2158u, 2130u, 2100u, 2067u, 2033u,
  1997u, 1959u, 1919u, 1878u, 1835u, 1791u, 1745u, 1698u,
  1650u, 1601u, 1551u, 1501u, 1450u, 1398u, 1346u, 1293u,
  1241u, 1189u, 1136u, 1084u, 1032u,  981u,  931u,  881u,
   832u,  784u,  737u,  691u,  647u,  604u,  563u,  523u,
   485u,  449u,  415u,  382u,  352u,  324u,  298u,  275u,
   253u,  234u,  218u,  204u,  193u,  184u,  177u,  173u,
   172u,  173u,  177u,  184u,  193u,  204u,  218u,  234u,
   253u,  275u,  298u,  324u,  352u,  382u,  415u,  449u,
   485u,  523u,  563u,  604u,  647u,  691u,  737u,  784u,
   832u,  881u,  931u,  981u, 1032u, 1084u, 1136u, 1189u
};

/* 三角 128 点：0 ~ 2482 对称，每级 1/64 满量程（旧的 8 点每级 1/4，台阶很明显） */
static const uint16_t s_tri128[128] =
{
      0u,   39u,   78u,  116u,  155u,  194u,  233u,  271u,
    310u,  349u,  388u,  427u,  465u,  504u,  543u,  582u,
    620u,  659u,  698u,  737u,  776u,  814u,  853u,  892u,
    931u,  970u, 1008u, 1047u, 1086u, 1125u, 1163u, 1202u,
   1241u, 1280u, 1319u, 1357u, 1396u, 1435u, 1474u, 1512u,
   1551u, 1590u, 1629u, 1668u, 1706u, 1745u, 1784u, 1823u,
   1862u, 1900u, 1939u, 1978u, 2017u, 2055u, 2094u, 2133u,
   2172u, 2211u, 2249u, 2288u, 2327u, 2366u, 2404u, 2443u,
   2482u, 2443u, 2404u, 2366u, 2327u, 2288u, 2249u, 2211u,
   2172u, 2133u, 2094u, 2055u, 2017u, 1978u, 1939u, 1900u,
   1862u, 1823u, 1784u, 1745u, 1706u, 1668u, 1629u, 1590u,
   1551u, 1512u, 1474u, 1435u, 1396u, 1357u, 1319u, 1280u,
   1241u, 1202u, 1163u, 1125u, 1086u, 1047u, 1008u,  970u,
    931u,  892u,  853u,  814u,  776u,  737u,  698u,  659u,
    620u,  582u,  543u,  504u,  465u,  427u,  388u,  349u,
    310u,  271u,  233u,  194u,  155u,  116u,   78u,   39u
};

/* 方波 2 点：±2V */
static const uint16_t s_sqr2[2] = { 2482u, 0u };

/*
 * 锯齿波 128 点：线性上升 0→2482（±2V），末点强制跳回 0 实现瞬时下降沿。
 * 与三角波用同样的满量程，峰值也对齐在 +2V。
 */
static const uint16_t s_saw128[128] =
{
      0u,   19u,   39u,   59u,   78u,   98u,  118u,  137u,
    157u,  177u,  196u,  216u,  236u,  256u,  275u,  295u,
    315u,  334u,  354u,  374u,  393u,  413u,  433u,  453u,
    472u,  492u,  512u,  531u,  551u,  571u,  590u,  610u,
    630u,  650u,  669u,  689u,  709u,  728u,  748u,  768u,
    787u,  807u,  827u,  847u,  866u,  886u,  906u,  925u,
    945u,  965u,  984u, 1004u, 1024u, 1044u, 1063u, 1083u,
   1103u, 1122u, 1142u, 1162u, 1181u, 1201u, 1221u, 1241u,
   1260u, 1280u, 1300u, 1319u, 1339u, 1359u, 1378u, 1398u,
   1418u, 1437u, 1457u, 1477u, 1497u, 1516u, 1536u, 1556u,
   1575u, 1595u, 1615u, 1634u, 1654u, 1674u, 1694u, 1713u,
   1733u, 1753u, 1772u, 1792u, 1812u, 1831u, 1851u, 1871u,
   1891u, 1910u, 1930u, 1950u, 1969u, 1989u, 2009u, 2028u,
   2048u, 2068u, 2088u, 2107u, 2127u, 2147u, 2166u, 2186u,
   2206u, 2225u, 2245u, 2265u, 2285u, 2304u, 2324u, 2344u,
   2363u, 2383u, 2403u, 2422u, 2442u, 2462u, 2482u,    0u
};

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
    case 4u: return AWG_MAX_SAW;
    default: return AWG_MAX_SQR;
  }
}

/* 按“频率 × 点数”反算 TIM5 的 PSC/ARR（72MHz 计数，低频率时自动加分频） */
static void awg_timer_set(uint32_t freq, uint32_t points)
{
  uint64_t need;
  uint64_t cnt;
  uint32_t psc = 0u;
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

  /* 每个点对应的 72MHz 计数 */
  cnt = (uint64_t)AWG_TIM_CLK_HZ / need;
  if (cnt < 2ull)
  {
    cnt = 2ull;
  }

  while ((cnt / (uint64_t)(psc + 1u)) > 65536ull)
  {
    psc++;
  }

  arr = (uint32_t)(cnt / (uint64_t)(psc + 1u));
  if (arr < 2u)
  {
    arr = 2u;
  }
  if (arr > 65536u)
  {
    arr = 65536u;
  }

  TIM5->PSC = (uint16_t)psc;
  TIM5->ARR = (uint16_t)(arr - 1u);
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
  if (wave > 4u)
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
      s_tab = s_sin128;
      s_len = (uint16_t)(sizeof(s_sin128) / sizeof(s_sin128[0]));
      break;
    case 2u:
      s_tab = s_tri128;
      s_len = (uint16_t)(sizeof(s_tri128) / sizeof(s_tri128[0]));
      break;
    case 4u:
      s_tab = s_saw128;
      s_len = (uint16_t)(sizeof(s_saw128) / sizeof(s_saw128[0]));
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
