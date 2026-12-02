/**
  ******************************************************************************
  * @file    app_clock.h
  * @brief   Software clock (TIM6 1 Hz) used by the USART time-sync experiment.
  *
  * Base version: no RTC, no battery backup, no automatic date roll-over.
  * The time source is the TIM6 update interrupt at exactly 1 Hz.
  ******************************************************************************
  */
#ifndef __APP_CLOCK_H
#define __APP_CLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

typedef struct
{
    uint16_t year;   /* 2000 .. 2099 */
    uint8_t  month;  /* 1 .. 12      */
    uint8_t  day;    /* 1 .. 31      */
    uint8_t  week;   /* 1 .. 7, 1 = Monday */
    uint8_t  hour;   /* 0 .. 23      */
    uint8_t  minute; /* 0 .. 59      */
    uint8_t  second; /* 0 .. 59      */
} AppTime_t;

extern volatile AppTime_t g_time;           /* current date and time        */
extern volatile uint32_t g_clock_version;   /* incremented on every change */
extern volatile uint8_t  g_date_fresh;      /* set when a packet is accepted */

void    App_ClockInit(void);
void    App_ClockTick1Hz(void);             /* called from TIM6 IRQ */
void    App_ClockGet(AppTime_t *out);       /* consistent snapshot  */
void    App_ClockSet(const AppTime_t *src); /* atomic commit        */
void    App_ClockAdjust(uint8_t field);     /* 0 = hour, 1 = minute, 2 = second */
uint8_t App_ClockDaysInMonth(uint16_t year, uint8_t month);
const char *App_ClockWeekName(uint8_t week);

#ifdef __cplusplus
}
#endif

#endif /* __APP_CLOCK_H */
