/**
  ******************************************************************************
  * @file    seg7.c
  * @brief   Six-digit 7-segment display, FSMC NE3, one digit per TIM7 interrupt.
  *
  * Hardware convention used by the course board:
  *   word written to 0x68000000 = (digit_select << 8) | segment_code
  *   digit_select is active low (0xFE selects digit 0),
  *   segment_code is active low for a common-anode display (0xC0 = "0").
  * Six digits are refreshed at 1 kHz / 6 = 167 Hz, which is flicker free.
  ******************************************************************************
  */
#include "seg7.h"
#include "main.h"

#define SEG7_BASE   ((volatile uint16_t *)0x68000000UL)

static const uint8_t k_seg_code[10] =
{
    0xC0U, 0xF9U, 0xA4U, 0xB0U, 0x99U, 0x92U, 0x82U, 0xF8U, 0x80U, 0x90U
};

static const uint8_t k_pos_code[6] =
{
    0xFEU, 0xFDU, 0xFBU, 0xF7U, 0xEFU, 0xDFU
};

static volatile uint8_t s_digit[6] = { 0U, 0U, 0U, 0U, 0U, 0U };
static uint8_t s_scan_index;

void Seg7_Init(void)
{
    s_scan_index = 0U;
    *SEG7_BASE = 0x0000U;             /* all segments and digits off */
}

void Seg7_SetTime(uint8_t hour, uint8_t minute, uint8_t second)
{
    uint8_t local[6];
    uint32_t primask;

    local[0] = (uint8_t)(hour / 10U);
    local[1] = (uint8_t)(hour % 10U);
    local[2] = (uint8_t)(minute / 10U);
    local[3] = (uint8_t)(minute % 10U);
    local[4] = (uint8_t)(second / 10U);
    local[5] = (uint8_t)(second % 10U);

    primask = __get_PRIMASK();
    __disable_irq();
    for (uint8_t i = 0U; i < 6U; i++) {
        s_digit[i] = local[i];
    }
    __set_PRIMASK(primask);
}

/* One digit per millisecond. Runs in the TIM7 interrupt, must stay short. */
void Seg7_Scan1ms(void)
{
    uint8_t index = s_scan_index;
    uint8_t seg = k_seg_code[s_digit[index] % 10U];

    /* Separator dots between HH.MM.SS: clear bit 7 to switch the dot on. */
    if (index == 1U || index == 3U) {
        seg = (uint8_t)(seg & 0x7FU);
    }
    *SEG7_BASE = (uint16_t)(((uint16_t)k_pos_code[index] << 8) | seg);

    s_scan_index = (uint8_t)((index + 1U) % 6U);
}
