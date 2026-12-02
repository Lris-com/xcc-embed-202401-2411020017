/**
  ******************************************************************************
  * @file    time_util.h
  * @brief   Pure calendar helpers shared by the clock and the USART protocol.
  *
  * No HAL dependency, so the same code can be compiled and unit-tested on a PC.
  ******************************************************************************
  */
#ifndef __TIME_UTIL_H
#define __TIME_UTIL_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Result of Time_PacketCheck(): 0 = accepted, otherwise the first field that
 * failed, so the device can answer TIME,ERR,<code>. */
#define TIME_CHECK_OK        0U
#define TIME_ERR_MONTH       1U
#define TIME_ERR_DAY         2U
#define TIME_ERR_WEEK        3U
#define TIME_ERR_HOUR        4U
#define TIME_ERR_MINUTE      5U
#define TIME_ERR_SECOND      6U

uint8_t Time_DaysInMonth(uint16_t year, uint8_t month);

/* packet = { year-2000, month, day, week, hour, minute, second } */
uint8_t Time_PacketIsValid(const uint8_t packet[7]);

/* Same rules, but returns which field was rejected (see TIME_ERR_*). */
uint8_t Time_PacketCheck(const uint8_t packet[7]);

#ifdef __cplusplus
}
#endif

#endif /* __TIME_UTIL_H */
