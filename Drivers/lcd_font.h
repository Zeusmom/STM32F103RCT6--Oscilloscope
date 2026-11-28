#ifndef LCD_FONT_H_
#define LCD_FONT_H_

#include <stdint.h>

#define LCD_FONT_FIRST   0x20u
#define LCD_FONT_LAST    0x7Eu
#define LCD_FONT_WIDTH   8u
#define LCD_FONT_HEIGHT  16u

extern const uint8_t lcd_font8x16[LCD_FONT_LAST - LCD_FONT_FIRST + 1][LCD_FONT_HEIGHT];

#endif /* LCD_FONT_H_ */
