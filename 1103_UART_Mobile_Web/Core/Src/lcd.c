/**
  ******************************************************************************
  * @file    lcd.c
  * @brief   ILI9341 LCD driver on FSMC NE4, whole-screen and character drawing.
  *
  * The panel is wired as a 16-bit FSMC SRAM: RS is driven by A6, so the command
  * register is at 0x6C000000 and the data register is at 0x6C000080.
  ******************************************************************************
  */
#include "lcd.h"
#include "lcdfont.h"
#include <string.h>

#define LCD_BASE           0x6C000000UL
#define LCD_REG_ADDR       ((volatile uint16_t *)(LCD_BASE))
#define LCD_RAM_ADDR       ((volatile uint16_t *)(LCD_BASE + 0x80UL))

static uint32_t lcd_id;

/* ------------------------------------------------------------------------- */
/* Low level bus access                                                      */
/* ------------------------------------------------------------------------- */
static inline void LCD_WriteReg(uint16_t reg)
{
    *LCD_REG_ADDR = reg;
}

static inline void LCD_WriteData(uint16_t data)
{
    *LCD_RAM_ADDR = data;
}

static inline uint16_t LCD_ReadData(void)
{
    return *LCD_RAM_ADDR;
}

static void LCD_SetWindow(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    LCD_WriteReg(0x2A);
    LCD_WriteData((uint16_t)(x1 >> 8));
    LCD_WriteData((uint16_t)(x1 & 0xFF));
    LCD_WriteData((uint16_t)(x2 >> 8));
    LCD_WriteData((uint16_t)(x2 & 0xFF));

    LCD_WriteReg(0x2B);
    LCD_WriteData((uint16_t)(y1 >> 8));
    LCD_WriteData((uint16_t)(y1 & 0xFF));
    LCD_WriteData((uint16_t)(y2 >> 8));
    LCD_WriteData((uint16_t)(y2 & 0xFF));

    LCD_WriteReg(0x2C);
}

/* ------------------------------------------------------------------------- */
/* Panel initialisation                                                      */
/* ------------------------------------------------------------------------- */
static void LCD_PanelInit(void)
{
    HAL_Delay(50);

    LCD_WriteReg(0xCF); LCD_WriteData(0x00); LCD_WriteData(0xC1); LCD_WriteData(0x30);
    LCD_WriteReg(0xED); LCD_WriteData(0x64); LCD_WriteData(0x03); LCD_WriteData(0x12); LCD_WriteData(0x81);
    LCD_WriteReg(0xE8); LCD_WriteData(0x85); LCD_WriteData(0x10); LCD_WriteData(0x7A);
    LCD_WriteReg(0xCB); LCD_WriteData(0x39); LCD_WriteData(0x2C); LCD_WriteData(0x00); LCD_WriteData(0x34); LCD_WriteData(0x02);
    LCD_WriteReg(0xF7); LCD_WriteData(0x20);
    LCD_WriteReg(0xEA); LCD_WriteData(0x00); LCD_WriteData(0x00);

    LCD_WriteReg(0xC0); LCD_WriteData(0x1B);           /* power control 1  */
    LCD_WriteReg(0xC1); LCD_WriteData(0x01);           /* power control 2  */
    LCD_WriteReg(0xC5); LCD_WriteData(0x30); LCD_WriteData(0x30); /* VCOM */
    LCD_WriteReg(0xC7); LCD_WriteData(0xB7);           /* VCOM offset      */

    LCD_WriteReg(0x36); LCD_WriteData(0x68);           /* MADCTL: landscape 320x240, BGR */
    LCD_WriteReg(0x3A); LCD_WriteData(0x55);           /* 16 bit / pixel   */

    LCD_WriteReg(0xB1); LCD_WriteData(0x00); LCD_WriteData(0x1A);
    LCD_WriteReg(0xB6); LCD_WriteData(0x0A); LCD_WriteData(0xA2);
    LCD_WriteReg(0xF2); LCD_WriteData(0x00);
    LCD_WriteReg(0x26); LCD_WriteData(0x01);

    LCD_WriteReg(0xE0);
    LCD_WriteData(0x0F); LCD_WriteData(0x2A); LCD_WriteData(0x28); LCD_WriteData(0x08);
    LCD_WriteData(0x0E); LCD_WriteData(0x08); LCD_WriteData(0x54); LCD_WriteData(0xA9);
    LCD_WriteData(0x43); LCD_WriteData(0x0A); LCD_WriteData(0x0F); LCD_WriteData(0x00);
    LCD_WriteData(0x00); LCD_WriteData(0x00); LCD_WriteData(0x00);

    LCD_WriteReg(0xE1);
    LCD_WriteData(0x00); LCD_WriteData(0x15); LCD_WriteData(0x17); LCD_WriteData(0x07);
    LCD_WriteData(0x11); LCD_WriteData(0x06); LCD_WriteData(0x2B); LCD_WriteData(0x56);
    LCD_WriteData(0x3C); LCD_WriteData(0x05); LCD_WriteData(0x10); LCD_WriteData(0x0F);
    LCD_WriteData(0x3F); LCD_WriteData(0x3F); LCD_WriteData(0x0F);

    LCD_WriteReg(0x11);                                /* sleep out        */
    HAL_Delay(120);
    LCD_WriteReg(0x29);                                /* display on       */
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */
uint32_t LCD_GetID(void)
{
    return lcd_id;
}

uint32_t LCD_ReadID(void)
{
    uint32_t id1, id2, id3;

    LCD_WriteReg(0xD3);
    (void)LCD_ReadData();                              /* dummy            */
    (void)LCD_ReadData();                              /* dummy            */
    id1 = (uint32_t)(LCD_ReadData() & 0x00FFU);
    id2 = (uint32_t)(LCD_ReadData() & 0x00FFU);
    id3 = (uint32_t)(LCD_ReadData() & 0x00FFU);
    return ((id1 << 16) | (id2 << 8) | id3);
}

void LCD_Init(void)
{
    HAL_Delay(20);                                     /* FSMC settle      */
    lcd_id = LCD_ReadID();
    LCD_PanelInit();
    LCD_Clear(LCD_WHITE);
}

void LCD_Clear(uint16_t color)
{
    uint32_t count = (uint32_t)LCD_WIDTH * LCD_HEIGHT;

    LCD_SetWindow(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1);
    while (count--) {
        LCD_WriteData(color);
    }
}

void LCD_Fill(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2, uint16_t color)
{
    uint32_t count;

    if (x1 >= x2 || y1 >= y2) {
        return;
    }
    if (x2 > LCD_WIDTH)  { x2 = LCD_WIDTH; }
    if (y2 > LCD_HEIGHT) { y2 = LCD_HEIGHT; }

    LCD_SetWindow(x1, y1, (uint16_t)(x2 - 1), (uint16_t)(y2 - 1));
    count = (uint32_t)(x2 - x1) * (uint32_t)(y2 - y1);
    while (count--) {
        LCD_WriteData(color);
    }
}

void LCD_DrawPoint(uint16_t x, uint16_t y, uint16_t color)
{
    if (x >= LCD_WIDTH || y >= LCD_HEIGHT) {
        return;
    }
    LCD_SetWindow(x, y, x, y);
    LCD_WriteData(color);
}

void LCD_ShowChar(uint16_t x, uint16_t y, char ch, uint8_t size,
                  uint16_t color, uint16_t background)
{
    const uint8_t *glyph;
    uint8_t width;
    uint8_t height;
    uint8_t stride;
    uint8_t row;
    uint8_t col;

    if ((uint8_t)ch < 0x20U || (uint8_t)ch > 0x7EU) {
        ch = ' ';
    }

    switch (size) {
    case LCD_SIZE32:
        glyph  = (const uint8_t *)LCD_Font16x32[(uint8_t)ch - 0x20U];
        width  = 16U; height = 32U;
        break;
    case LCD_SIZE24:
        glyph  = (const uint8_t *)LCD_Font12x24[(uint8_t)ch - 0x20U];
        width  = 12U; height = 24U;
        break;
    default:
        glyph  = (const uint8_t *)LCD_Font8x16[(uint8_t)ch - 0x20U];
        width  = 8U; height = 16U;
        break;
    }
    stride = (uint8_t)((width + 7U) / 8U);

    if ((x + width) > LCD_WIDTH || (y + height) > LCD_HEIGHT) {
        return;
    }

    LCD_SetWindow(x, y, (uint16_t)(x + width - 1U), (uint16_t)(y + height - 1U));
    for (row = 0; row < height; row++) {
        for (col = 0; col < width; col++) {
            uint8_t bits = glyph[(uint32_t)row * stride + (col / 8U)];
            LCD_WriteData((bits & (0x80U >> (col % 8U))) ? color : background);
        }
    }
}

void LCD_ShowString(uint16_t x, uint16_t y, const char *str, uint8_t size,
                    uint16_t color, uint16_t background)
{
    uint16_t cx = x;
    uint16_t step = (uint16_t)(size / 2U);

    if (str == NULL) {
        return;
    }
    while (*str != '\0') {
        if (cx + step > LCD_WIDTH) {
            break;
        }
        LCD_ShowChar(cx, y, *str, size, color, background);
        cx = (uint16_t)(cx + step);
        str++;
    }
}

void LCD_ShowStringCentered(uint16_t x0, uint16_t x1, uint16_t y,
                            const char *str, uint8_t size,
                            uint16_t color, uint16_t background)
{
    uint16_t len;
    uint16_t step = (uint16_t)(size / 2U);
    uint16_t width;
    uint16_t x;

    if (str == NULL) {
        return;
    }
    len = (uint16_t)strlen(str);
    width = (uint16_t)(len * step);
    x = (uint16_t)(x0 + ((x1 - x0) > width ? ((x1 - x0) - width) / 2U : 0U));
    LCD_ShowString(x, y, str, size, color, background);
}

