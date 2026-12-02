/**
  ******************************************************************************
  * @file    app_clock.c
  * @brief   Software clock driven by the TIM6 1 Hz interrupt.
  *
  * TIM6 runs from the 84 MHz APB1 timer clock:
  *   84 000 000 / (8399 + 1) / (9999 + 1) = 1 Hz.
  ******************************************************************************
  */
#include "app_clock.h"
#include "time_util.h"
#include "main.h"

/* Power-on default, taken from the protocol example in the laboratory manual:
 * 2026-11-28 (Saturday) 09:41:33. */
volatile AppTime_t g_time =
{
    2026U, 11U, 28U, 6U, 9U, 41U, 33U
};

volatile uint32_t g_clock_version = 0U;
volatile uint8_t  g_date_fresh    = 0U;

static const char *const k_week_name[7] =
{
    "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY",
    "FRIDAY", "SATURDAY", "SUNDAY"
};

#define CLOCK_IRQ_INDEX   (TIM6_DAC_IRQn >> 5)
#define CLOCK_IRQ_BIT     (1UL << (TIM6_DAC_IRQn & 0x1FU))

/* Mask only the TIM6 interrupt. DHT11 edge capture and USART reception keep
 * running while the seven fields are committed. Returns 1 if TIM6 was enabled. */
static uint32_t Clock_Lock(void)
{
    uint32_t was_enabled = (NVIC->ISER[CLOCK_IRQ_INDEX] & CLOCK_IRQ_BIT) ? 1UL : 0UL;

    NVIC->ICER[CLOCK_IRQ_INDEX] = CLOCK_IRQ_BIT;
    __DSB();
    __ISB();
    return was_enabled;
}

static void Clock_Unlock(uint32_t was_enabled)
{
    if (was_enabled != 0UL) {
        NVIC->ISER[CLOCK_IRQ_INDEX] = CLOCK_IRQ_BIT;
        __DSB();
        __ISB();
    }
}

void App_ClockInit(void)
{
    g_clock_version = 0U;
    g_date_fresh    = 0U;
}

uint8_t App_ClockDaysInMonth(uint16_t year, uint8_t month)
{
    return Time_DaysInMonth(year, month);
}

const char *App_ClockWeekName(uint8_t week)
{
    if (week < 1U || week > 7U) {
        return "-------";
    }
    return k_week_name[week - 1U];
}

/* Called from the TIM6 update interrupt, once per second.
 * Base version deliberately keeps the date when 23:59:59 rolls over. */
void App_ClockTick1Hz(void)
{
    if (++g_time.second >= 60U) {
        g_time.second = 0U;
        if (++g_time.minute >= 60U) {
            g_time.minute = 0U;
            if (++g_time.hour >= 24U) {
                g_time.hour = 0U;
                /* Date is not advanced: see "功能边界" in the requirements. */
            }
        }
    }
    g_clock_version++;
}

void App_ClockGet(AppTime_t *out)
{
    uint32_t lock;

    if (out == 0) {
        return;
    }
    lock = Clock_Lock();
    *out = g_time;
    Clock_Unlock(lock);
}

/* Commit a fully validated packet.  Only TIM6 is masked so that a seven-field
 * update cannot be interleaved with a one-second tick. */
void App_ClockSet(const AppTime_t *src)
{
    uint32_t lock;

    if (src == 0) {
        return;
    }
    lock = Clock_Lock();
    g_time = *src;
    g_clock_version++;
    g_date_fresh = 1U;
    Clock_Unlock(lock);
}

void App_ClockAdjust(uint8_t field)
{
    uint32_t lock = Clock_Lock();

    switch (field) {
    case 0U:
        g_time.hour = (uint8_t)((g_time.hour + 1U) % 24U);
        break;
    case 1U:
        g_time.minute = (uint8_t)((g_time.minute + 1U) % 60U);
        break;
    case 2U:
        g_time.second = (uint8_t)((g_time.second + 1U) % 60U);
        break;
    default:
        break;
    }
    g_clock_version++;
    Clock_Unlock(lock);
}
