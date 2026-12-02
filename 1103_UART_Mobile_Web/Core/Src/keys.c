/**
  ******************************************************************************
  * @file    keys.c
  * @brief   Debounced polling of the PE0/PE1/PE2 time-adjust buttons.
  ******************************************************************************
  */
#include "keys.h"
#include "app_clock.h"
#include "main.h"

#define KEY_COUNT        3U
#define KEY_DEBOUNCE_MS  20U

static const uint16_t k_key_pin[KEY_COUNT] =
{
    GPIO_PIN_0, GPIO_PIN_1, GPIO_PIN_2
};

static uint8_t  s_raw[KEY_COUNT];
static uint8_t  s_stable[KEY_COUNT];
static uint32_t s_change_tick[KEY_COUNT];

void Keys_Init(void)
{
    for (uint8_t i = 0U; i < KEY_COUNT; i++) {
        s_raw[i]       = 1U;
        s_stable[i]    = 1U;
        s_change_tick[i] = HAL_GetTick();
    }
}

void Keys_Task(void)
{
    uint32_t now = HAL_GetTick();

    for (uint8_t i = 0U; i < KEY_COUNT; i++) {
        uint8_t raw = (HAL_GPIO_ReadPin(GPIOE, k_key_pin[i]) == GPIO_PIN_RESET) ? 0U : 1U;

        if (raw != s_raw[i]) {
            s_raw[i] = raw;
            s_change_tick[i] = now;
        } else if (raw != s_stable[i] &&
                   (uint32_t)(now - s_change_tick[i]) >= KEY_DEBOUNCE_MS) {
            s_stable[i] = raw;
            if (raw == 0U) {
                /* PE0 -> hour, PE1 -> minute, PE2 -> second */
                App_ClockAdjust((uint8_t)i);
            }
        }
    }
}
