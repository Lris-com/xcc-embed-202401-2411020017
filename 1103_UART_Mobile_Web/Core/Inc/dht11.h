/**
  ******************************************************************************
  * @file    dht11.h
  * @brief   DHT11 on PC13: EXTI + DWT pulse-width capture, non-blocking task.
  *
  * Adapted from the Chapter 17 bit-band driver. Differences:
  *   - the 40-bit frame is validated (checksum) before it replaces old data,
  *   - every failure is reported through dht11.status instead of returning 0,
  *   - acquisition is a state machine driven from the main loop, so a sensor
  *     timeout never blocks the clock, the USART or the display scan,
  *   - at least 2 s between two acquisitions, as required by the manual.
  ******************************************************************************
  */
#ifndef __DHT11_H
#define __DHT11_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* status values */
#define DHT11_OK          0U   /* frame received and checksum correct */
#define DHT11_ERR_TIMEOUT 1U   /* no response or fewer than 41 pulses  */
#define DHT11_ERR_WIDTH   2U   /* a pulse width is outside the DHT11 range */
#define DHT11_ERR_SUM     3U   /* checksum mismatch */

typedef struct
{
    uint32_t attempts;
    uint32_t successes;
    uint32_t failures;
    uint8_t  raw[5];     /* humidity int, humidity dec, temp int, temp dec/sign, sum */
    uint8_t  valid;      /* at least one frame has been accepted */
    uint8_t  status;     /* DHT11_OK / ERR_TIMEOUT / ERR_WIDTH / ERR_SUM */
} DHT11_State;

extern volatile DHT11_State dht11;
extern volatile uint32_t   dht11_seq;   /* incremented on every accepted frame */

void DHT11_Init(void);
void DHT11_Task(void);
void DHT11_EdgeIRQ(void);

/* Display helpers, value x 10 (e.g. 253 means 25.3). */
int16_t DHT11_TemperatureX10(void);
uint16_t DHT11_HumidityX10(void);

#ifdef __cplusplus
}
#endif

#endif /* __DHT11_H__ */
