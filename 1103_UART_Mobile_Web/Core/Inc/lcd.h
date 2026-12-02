/**
  ******************************************************************************
  * @file    lcd.h
  * @brief   ILI9341 320x240 LCD driver on FSMC NE4 (A6 = RS).
  *
  * Wiring on the 星火 STM32F407ZET6 board (same as Chapter 7/11 projects):
  *   FSMC_NE4 -> LCD CS, FSMC_A6 -> LCD RS, FSMC_D0..D15 -> LCD data bus
  *   Command register : 0x6C000000 (A6 = 0)
  *   Data    register : 0x6C000080 (A6 = 1)
  ******************************************************************************
  */
#ifndef __LCD_H
#define __LCD_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Panel geometry in landscape orientation. */
#define LCD_WIDTH   320U
#define LCD_HEIGHT  240U

/* RGB565 colours. */
#define LCD_WHITE   0xFFFFU
#define LCD_BLACK   0x0000U
#define LCD_BLUE    0x001FU
#define LCD_RED     0xF800U
#define LCD_GREEN   0x07E0U
#define LCD_YELLOW  0xFFE0U
#define LCD_CYAN    0x07FFU
#define LCD_GRAY    0x8410U
#define LCD_DARKBLUE 0x0010U

/* Character sizes: height in pixels, width = height / 2. */
#define LCD_SIZE16  16U
#define LCD_SIZE24  24U
#define LCD_SIZE32  32U

void     LCD_Init(void);
void     LCD_Clear(uint16_t color);

/* Rectangle fill, half-open: x in [x1, x2), y in [y1, y2). */
void     LCD_Fill(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color);

void     LCD_DrawPoint(uint16_t x, uint16_t y, uint16_t color);
void     LCD_ShowChar(uint16_t x, uint16_t y, char ch, uint8_t size,
                      uint16_t color, uint16_t background);
void     LCD_ShowString(uint16_t x, uint16_t y, const char *str, uint8_t size,
                        uint16_t color, uint16_t background);
/* Draw a string centred horizontally inside [x0, x1). */
void     LCD_ShowStringCentered(uint16_t x0, uint16_t x1, uint16_t y,
                                const char *str, uint8_t size,
                                uint16_t color, uint16_t background);
uint32_t LCD_ReadID(void);
uint32_t LCD_GetID(void);

#ifdef __cplusplus
}
#endif

#endif /* __LCD_H */

