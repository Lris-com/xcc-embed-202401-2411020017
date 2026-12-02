/**
  ******************************************************************************
  * @file    dht11.c
  * @brief   DHT11 single-wire driver on PC13 (open drain, external 4.7k pull-up).
  *
  * Sequence for one acquisition:
  *   1. wait >= 2 s since the previous attempt (power-on included),
  *   2. drive the line low for 20 ms,
  *   3. release the line and switch PC13 to EXTI rising/falling,
  *   4. the sensor answers with 80 us low + 80 us high, then 40 data bits,
  *      each bit = 50 us low + (26..28 us high = 0) or (70 us high = 1),
  *   5. DWT->CYCCNT timestamps the edges, the task decodes and checksums.
  ******************************************************************************
  */
#include "dht11.h"

#define DHT11_GPIO        GPIOC
#define DHT11_PIN         GPIO_PIN_13

#define DHT11_START_MS    2100U   /* power-on / inter-frame delay */
#define DHT11_LOW_MS      20U     /* host start pulse            */
#define DHT11_CAPTURE_MS  10U     /* maximum time for 41 pulses  */
#define DHT11_PULSES      41U     /* 1 response + 40 data        */

#define DHT11_1_MIN_US    48U     /* high time threshold for a '1' */
#define DHT11_EDGE_MIN_US 15U
#define DHT11_EDGE_MAX_US 120U

/* Bit-band alias of GPIOC->ODR bit 13: writing 1 releases the open-drain line. */
#define DHT11_DQ_OUT  (*(volatile uint32_t *)(0x42000000UL + \
                       ((GPIOC_BASE + 0x14UL - 0x40000000UL) * 32UL) + (13UL * 4UL)))

typedef enum
{
    DHT11_PHASE_IDLE = 0,
    DHT11_PHASE_LOW,
    DHT11_PHASE_CAPTURE
} DHT11_Phase;

volatile DHT11_State  dht11;
volatile uint32_t     dht11_seq;

static volatile uint32_t s_pulse[DHT11_PULSES];
static volatile uint32_t s_rise_cycles;
static volatile uint8_t  s_pulse_count;
static volatile uint8_t  s_armed;
static volatile uint8_t  s_saw_rise;
static volatile uint8_t  s_saw_low;

static DHT11_Phase s_phase;
static uint32_t    s_phase_tick;
static uint32_t    s_cycles_per_us;

void DHT11_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_SYSCFG_CLK_ENABLE();

    /* DWT cycle counter for microsecond resolution. */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    s_cycles_per_us = SystemCoreClock / 1000000UL;

    DHT11_DQ_OUT = 1U;                 /* release the bus */

    gpio.Pin   = DHT11_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DHT11_GPIO, &gpio);

    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 1U, 0U);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

    s_phase      = DHT11_PHASE_IDLE;
    s_phase_tick = HAL_GetTick();
    dht11.status = DHT11_ERR_TIMEOUT;
}

/* EXTI15_10 context: only timestamps edges, never waits. */
void DHT11_EdgeIRQ(void)
{
    uint32_t now = DWT->CYCCNT;

    if (s_armed == 0U) {
        return;
    }
    if ((DHT11_GPIO->IDR & DHT11_PIN) != 0U) {          /* rising edge  */
        if (s_saw_low != 0U) {
            s_rise_cycles = now;
            s_saw_rise = 1U;
        }
    } else {                                            /* falling edge */
        s_saw_low = 1U;
        if (s_saw_rise != 0U) {
            if (s_pulse_count < DHT11_PULSES) {
                s_pulse[s_pulse_count] = now - s_rise_cycles;
                s_pulse_count++;
            }
            s_saw_rise = 0U;
        }
    }
}

static void DHT11_StartLow(uint32_t now)
{
    GPIO_InitTypeDef gpio = {0};

    /* No EXTI while the line is driven low by the host. */
    EXTI->IMR &= ~((uint32_t)DHT11_PIN);
    s_armed = 0U;
    DHT11_DQ_OUT = 0U;

    gpio.Pin   = DHT11_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(DHT11_GPIO, &gpio);

    dht11.attempts++;
    s_phase_tick = now;
    s_phase = DHT11_PHASE_LOW;
}

static void DHT11_ReleaseAndArm(uint32_t now)
{
    GPIO_InitTypeDef gpio = {0};

    s_pulse_count = 0U;
    s_saw_low     = 0U;
    s_saw_rise    = 0U;
    s_armed       = 1U;

    __HAL_GPIO_EXTI_CLEAR_IT(DHT11_PIN);

    gpio.Pin   = DHT11_PIN;
    gpio.Mode  = GPIO_MODE_IT_RISING_FALLING;
    gpio.Pull  = GPIO_NOPULL;          /* R25 pulls the line up externally */
    HAL_GPIO_Init(DHT11_GPIO, &gpio);

    DHT11_DQ_OUT = 1U;                 /* redundant, line is already released */
    s_phase_tick = now;
    s_phase = DHT11_PHASE_CAPTURE;
}

static void DHT11_Decode(void)
{
    uint8_t raw[5] = { 0U, 0U, 0U, 0U, 0U };
    uint8_t status;
    uint8_t sum;
    uint32_t cycles_per_us = (s_cycles_per_us != 0U) ? s_cycles_per_us : 168U;

    if (s_pulse_count != DHT11_PULSES) {
        status = DHT11_ERR_TIMEOUT;
    } else {
        status = DHT11_OK;

        for (uint8_t i = 0U; i < 40U; i++) {
            uint32_t us = s_pulse[i + 1U] / cycles_per_us;

            if (us < DHT11_EDGE_MIN_US || us > DHT11_EDGE_MAX_US) {
                status = DHT11_ERR_WIDTH;
            }
            raw[i / 8U] = (uint8_t)(raw[i / 8U] << 1);
            if (us > DHT11_1_MIN_US) {
                raw[i / 8U] |= 0x01U;
            }
        }

        sum = (uint8_t)(raw[0] + raw[1] + raw[2] + raw[3]);
        if (status == DHT11_OK && sum != raw[4]) {
            status = DHT11_ERR_SUM;
        }
    }

    if (status == DHT11_OK) {
        for (uint8_t i = 0U; i < 5U; i++) {
            dht11.raw[i] = raw[i];
        }
        dht11.valid = 1U;
        dht11.successes++;
        dht11_seq++;
    } else {
        dht11.failures++;              /* previous valid data is kept */
    }
    dht11.status = status;
}

/* Called from the main loop as often as possible; never blocks. */
void DHT11_Task(void)
{
    uint32_t now = HAL_GetTick();

    switch (s_phase) {
    case DHT11_PHASE_IDLE:
        if ((uint32_t)(now - s_phase_tick) >= DHT11_START_MS) {
            DHT11_StartLow(now);
        }
        break;

    case DHT11_PHASE_LOW:
        if ((uint32_t)(now - s_phase_tick) >= DHT11_LOW_MS) {
            DHT11_ReleaseAndArm(now);
        }
        break;

    case DHT11_PHASE_CAPTURE:
        if (s_pulse_count < DHT11_PULSES &&
            (uint32_t)(now - s_phase_tick) < DHT11_CAPTURE_MS) {
            break;
        }
        s_armed = 0U;
        EXTI->IMR &= ~((uint32_t)DHT11_PIN);
        DHT11_Decode();
        s_phase_tick = HAL_GetTick();
        s_phase = DHT11_PHASE_IDLE;
        break;

    default:
        s_phase = DHT11_PHASE_IDLE;
        s_phase_tick = now;
        break;
    }
}

int16_t DHT11_TemperatureX10(void)
{
    int16_t value = (int16_t)((int16_t)dht11.raw[2] * 10);

    value = (int16_t)(value + (int16_t)(dht11.raw[3] & 0x7FU));
    if ((dht11.raw[3] & 0x80U) != 0U) {
        value = (int16_t)(-value);
    }
    return value;
}

uint16_t DHT11_HumidityX10(void)
{
    return (uint16_t)(((uint16_t)dht11.raw[0] * 10U) + (uint16_t)(dht11.raw[1] & 0x0FU));
}
