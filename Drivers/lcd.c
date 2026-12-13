/*
 * lcd.c
 * ST7789 240x320 SPI 驱动：命令/数据走阻塞 SPI，像素块走 DMA。
 */

#include "lcd.h"
#include "lcd_font.h"
#include "main.h"

#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#include <string.h>

extern SPI_HandleTypeDef hspi1;

#define LCD_DMA_TIMEOUT_MS   1000u

static SemaphoreHandle_t s_dma_sem = NULL;
static uint16_t s_line[LCD_LINE_MAX];          /* RGB565 */
static uint8_t  s_wire[LCD_LINE_MAX * 2u];     /* 高字节先发 */

/* ---------- 片选 / 数据命令 ---------- */

static void lcd_cs(uint8_t active)
{
  HAL_GPIO_WritePin(LCD_NSS_GPIO_Port, LCD_NSS_Pin,
                    (active != 0u) ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

static void lcd_dc(uint8_t data)
{
  HAL_GPIO_WritePin(LCD_RS_GPIO_Port, LCD_RS_Pin,
                    (data != 0u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void lcd_cmd(uint8_t cmd)
{
  lcd_dc(0u);
  lcd_cs(1u);
  (void)HAL_SPI_Transmit(&hspi1, &cmd, 1u, 100u);
  lcd_cs(0u);
}

static void lcd_cmd_data(uint8_t cmd, const uint8_t *data, uint16_t len)
{
  lcd_cmd(cmd);

  if (len > 0u)
  {
    lcd_dc(1u);
    lcd_cs(1u);
    (void)HAL_SPI_Transmit(&hspi1, (uint8_t *)data, len, 100u);
    lcd_cs(0u);
  }
}

/* ---------- DMA ---------- */

static void lcd_dma_xfer(const uint8_t *buf, uint16_t len)
{
  if ((s_dma_sem == NULL) || (len == 0u))
  {
    return;
  }

  (void)xSemaphoreTake(s_dma_sem, 0u);   /* 清掉可能残留的信号 */

  if (HAL_SPI_Transmit_DMA(&hspi1, (uint8_t *)buf, len) != HAL_OK)
  {
    return;
  }

  if (xSemaphoreTake(s_dma_sem, pdMS_TO_TICKS(LCD_DMA_TIMEOUT_MS)) != pdTRUE)
  {
    (void)HAL_SPI_Abort(&hspi1);
  }
}

void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *hspi)
{
  BaseType_t woken = pdFALSE;

  if ((hspi->Instance == SPI1) && (s_dma_sem != NULL))
  {
    (void)xSemaphoreGiveFromISR(s_dma_sem, &woken);
    portYIELD_FROM_ISR(woken);
  }
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *hspi)
{
  BaseType_t woken = pdFALSE;

  if ((hspi->Instance == SPI1) && (s_dma_sem != NULL))
  {
    (void)xSemaphoreGiveFromISR(s_dma_sem, &woken);
    portYIELD_FROM_ISR(woken);
  }
}

/* ---------- 底层绘制 ---------- */

static void lcd_set_window(uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{
  uint8_t buf[4];
  uint16_t x1 = (uint16_t)(x + w - 1u);
  uint16_t y1 = (uint16_t)(y + h - 1u);

  buf[0] = (uint8_t)(x >> 8);
  buf[1] = (uint8_t)x;
  buf[2] = (uint8_t)(x1 >> 8);
  buf[3] = (uint8_t)x1;
  lcd_cmd_data(0x2Au, buf, 4u);

  buf[0] = (uint8_t)(y >> 8);
  buf[1] = (uint8_t)y;
  buf[2] = (uint8_t)(y1 >> 8);
  buf[3] = (uint8_t)y1;
  lcd_cmd_data(0x2Bu, buf, 4u);

  lcd_cmd(0x2Cu);   /* RAMWR */
}

static void lcd_swap_to_wire(const uint16_t *src, uint16_t n)
{
  uint16_t i;

  for (i = 0u; i < n; i++)
  {
    uint16_t c = src[i];
    s_wire[2u * i]      = (uint8_t)(c >> 8);
    s_wire[2u * i + 1u] = (uint8_t)c;
  }
}

uint16_t *LCD_GetLineBuffer(void)
{
  return s_line;
}

void LCD_PushLine(uint16_t x, uint16_t y, uint16_t w)
{
  if ((x >= LCD_WIDTH) || (y >= LCD_HEIGHT))
  {
    return;
  }
  if (w > LCD_LINE_MAX)
  {
    w = LCD_LINE_MAX;
  }
  if ((uint32_t)x + w > LCD_WIDTH)
  {
    w = (uint16_t)(LCD_WIDTH - x);
  }
  if (w == 0u)
  {
    return;
  }

  lcd_swap_to_wire(s_line, w);
  lcd_set_window(x, y, w, 1u);

  lcd_dc(1u);
  lcd_cs(1u);
  lcd_dma_xfer(s_wire, (uint16_t)(w * 2u));
  lcd_cs(0u);
}

void LCD_PushPixels(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                    const uint16_t *colors)
{
  uint16_t row;
  uint16_t col;

  if ((colors == NULL) || (w == 0u) || (h == 0u) || (w > LCD_LINE_MAX) ||
      (x >= LCD_WIDTH) || (y >= LCD_HEIGHT) ||
      ((uint32_t)x + w > LCD_WIDTH) || ((uint32_t)y + h > LCD_HEIGHT))
  {
    return;
  }

  lcd_set_window(x, y, w, h);
  lcd_dc(1u);
  lcd_cs(1u);

  for (row = 0u; row < h; row++)
  {
    for (col = 0u; col < w; col++)
    {
      /* LVGL 提供肉眼预期颜色，反显面板需逐像素取反后再按高字节发送 */
      uint16_t c = (uint16_t)~colors[(uint32_t)row * w + col];
      s_wire[2u * col] = (uint8_t)(c >> 8);
      s_wire[2u * col + 1u] = (uint8_t)c;
    }
    lcd_dma_xfer(s_wire, (uint16_t)(w * 2u));
  }

  lcd_cs(0u);
}

void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
  uint16_t i;
  uint16_t row;

  if ((x >= LCD_WIDTH) || (y >= LCD_HEIGHT) || (w == 0u) || (h == 0u))
  {
    return;
  }
  if ((uint32_t)x + w > LCD_WIDTH)
  {
    w = (uint16_t)(LCD_WIDTH - x);
  }
  if ((uint32_t)y + h > LCD_HEIGHT)
  {
    h = (uint16_t)(LCD_HEIGHT - y);
  }

  for (i = 0u; i < w; i++)
  {
    s_line[i] = color;
  }
  lcd_swap_to_wire(s_line, w);

  lcd_set_window(x, y, w, h);
  lcd_dc(1u);
  lcd_cs(1u);
  for (row = 0u; row < h; row++)
  {
    lcd_dma_xfer(s_wire, (uint16_t)(w * 2u));
  }
  lcd_cs(0u);
}

void LCD_Clear(uint16_t color)
{
  LCD_FillRect(0u, 0u, LCD_WIDTH, LCD_HEIGHT, color);
}

void LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
  if ((x >= LCD_WIDTH) || (y >= LCD_HEIGHT))
  {
    return;
  }

  s_line[0] = color;
  lcd_swap_to_wire(s_line, 1u);

  lcd_set_window(x, y, 1u, 1u);
  lcd_dc(1u);
  lcd_cs(1u);
  lcd_dma_xfer(s_wire, 2u);
  lcd_cs(0u);
}

void LCD_DrawHLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color)
{
  LCD_FillRect(x, y, w, 1u, color);
}

void LCD_DrawVLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color)
{
  LCD_FillRect(x, y, 1u, h, color);
}

void LCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
  if ((w < 2u) || (h < 2u))
  {
    return;
  }

  LCD_DrawHLine(x, y, w, color);
  LCD_DrawHLine(x, (uint16_t)(y + h - 1u), w, color);
  LCD_DrawVLine(x, y, h, color);
  LCD_DrawVLine((uint16_t)(x + w - 1u), y, h, color);
}

void LCD_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color)
{
  int16_t dx = (x1 > x0) ? (int16_t)(x1 - x0) : (int16_t)(x0 - x1);
  int16_t dy = (y1 > y0) ? (int16_t)(y0 - y1) : (int16_t)(y1 - y0);
  int16_t sx = (x0 < x1) ? 1 : -1;
  int16_t sy = (y0 < y1) ? 1 : -1;
  int16_t err = (int16_t)(dx + dy);

  for (;;)
  {
    LCD_DrawPixel((uint16_t)x0, (uint16_t)y0, color);
    if ((x0 == x1) && (y0 == y1))
    {
      break;
    }
    {
      int16_t e2 = (int16_t)(2 * err);
      if (e2 >= dy)
      {
        err = (int16_t)(err + dy);
        x0 = (int16_t)(x0 + sx);
      }
      if (e2 <= dx)
      {
        err = (int16_t)(err + dx);
        y0 = (int16_t)(y0 + sy);
      }
    }
  }
}

void LCD_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg)
{
  uint16_t len;
  uint16_t width;
  uint16_t row;
  uint16_t i;

  if (str == NULL)
  {
    return;
  }

  len = (uint16_t)strlen(str);
  if ((len == 0u) || (x >= LCD_WIDTH) || (y >= LCD_HEIGHT))
  {
    return;
  }

  width = (uint16_t)(len * LCD_FONT_WIDTH);
  if ((uint32_t)x + width > LCD_WIDTH)
  {
    width = (uint16_t)(LCD_WIDTH - x);
    len = (uint16_t)(width / LCD_FONT_WIDTH);
    width = (uint16_t)(len * LCD_FONT_WIDTH);
  }
  if (len == 0u)
  {
    return;
  }

  for (row = 0u; row < LCD_FONT_HEIGHT; row++)
  {
    if ((uint32_t)y + row >= LCD_HEIGHT)
    {
      break;
    }

    for (i = 0u; i < width; i++)
    {
      s_line[i] = bg;
    }

    for (i = 0u; i < len; i++)
    {
      uint8_t ch = (uint8_t)str[i];
      uint8_t bits;
      uint8_t b;

      if ((ch < LCD_FONT_FIRST) || (ch > LCD_FONT_LAST))
      {
        ch = (uint8_t)' ';
      }

      bits = lcd_font8x16[ch - LCD_FONT_FIRST][row];
      for (b = 0u; b < LCD_FONT_WIDTH; b++)
      {
        if ((bits & (uint8_t)(0x80u >> b)) != 0u)
        {
          s_line[(uint16_t)(i * LCD_FONT_WIDTH + b)] = fg;
        }
      }
    }

    LCD_PushLine(x, (uint16_t)(y + row), width);
  }
}

/* ---------- 初始化 ---------- */

static uint8_t lcd_madctl_value(void)
{
#if (LCD_ROTATION == 0)
  return 0x00u;
#elif (LCD_ROTATION == 1)
  return 0x60u;
#elif (LCD_ROTATION == 2)
  return 0xC0u;
#else
  return 0xA0u;
#endif
}

void LCD_Backlight(bool on)
{
  HAL_GPIO_WritePin(LCD_BL_GPIO_Port, LCD_BL_Pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void LCD_Init(void)
{
  static const uint8_t porctrl[] = { 0x0Cu, 0x0Cu, 0x00u, 0x33u, 0x33u };
  static const uint8_t gctrl[]   = { 0x35u };
  static const uint8_t vcoms[]   = { 0x1Au };
  static const uint8_t lcmctrl[] = { 0x2Cu };
  static const uint8_t vdvrh[]   = { 0x01u };
  static const uint8_t vrhs[]    = { 0x12u };
  static const uint8_t vdvs[]    = { 0x20u };
  static const uint8_t frctrl[]  = { 0x0Fu };
  static const uint8_t pwctrl[]  = { 0xA4u, 0xA1u };
  static const uint8_t pgamma[]  = { 0xD0u, 0x04u, 0x0Du, 0x11u, 0x13u, 0x2Bu, 0x3Fu,
                                     0x54u, 0x4Cu, 0x18u, 0x0Du, 0x0Bu, 0x1Fu, 0x23u };
  static const uint8_t ngamma[]  = { 0xD0u, 0x04u, 0x0Cu, 0x11u, 0x13u, 0x2Cu, 0x3Fu,
                                     0x44u, 0x51u, 0x2Fu, 0x1Fu, 0x1Fu, 0x20u, 0x23u };
  uint8_t value;

  if (s_dma_sem == NULL)
  {
    s_dma_sem = xSemaphoreCreateBinary();
    if (s_dma_sem == NULL)
    {
      Error_Handler();
    }
  }

  LCD_Backlight(false);

  /* 硬件复位 */
  HAL_GPIO_WritePin(LCD_RST_GPIO_Port, LCD_RST_Pin, GPIO_PIN_RESET);
  vTaskDelay(pdMS_TO_TICKS(10));
  HAL_GPIO_WritePin(LCD_RST_GPIO_Port, LCD_RST_Pin, GPIO_PIN_SET);
  vTaskDelay(pdMS_TO_TICKS(120));

  lcd_cmd(0x01u);                        /* SWRESET */
  vTaskDelay(pdMS_TO_TICKS(150));
  lcd_cmd(0x11u);                        /* SLPOUT */
  vTaskDelay(pdMS_TO_TICKS(120));

  value = lcd_madctl_value();
  lcd_cmd_data(0x36u, &value, 1u);       /* MADCTL */
  value = 0x55u;                         /* 16bit/pixel */
  lcd_cmd_data(0x3Au, &value, 1u);       /* COLMOD */

  lcd_cmd_data(0xB2u, porctrl, sizeof(porctrl));
  lcd_cmd_data(0xB7u, gctrl, sizeof(gctrl));
  lcd_cmd_data(0xBBu, vcoms, sizeof(vcoms));
  lcd_cmd_data(0xC0u, lcmctrl, sizeof(lcmctrl));
  lcd_cmd_data(0xC2u, vdvrh, sizeof(vdvrh));
  lcd_cmd_data(0xC3u, vrhs, sizeof(vrhs));
  lcd_cmd_data(0xC4u, vdvs, sizeof(vdvs));
  lcd_cmd_data(0xC6u, frctrl, sizeof(frctrl));
  lcd_cmd_data(0xD0u, pwctrl, sizeof(pwctrl));
  lcd_cmd_data(0xE0u, pgamma, sizeof(pgamma));
  lcd_cmd_data(0xE1u, ngamma, sizeof(ngamma));

  lcd_cmd(0x21u);                        /* INVON：本屏需要反显，颜色按“反色发送”理解 */
  lcd_cmd(0x13u);                        /* NORON */
  lcd_cmd(0x29u);                        /* DISPON */
  vTaskDelay(pdMS_TO_TICKS(20));
}
