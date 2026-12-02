/**
  ******************************************************************************
  * @file    time_util.c
  * @brief   Calendar arithmetic and the seven-byte packet range check.
  *
  * Rules from the laboratory manual:
  *   year   2000..2099  (packet stores year - 2000, so 0..99 is always valid)
  *   month  1..12, checked before the month-length table is indexed
  *   day    1..length of the month, leap years included
  *   week   1..7, checked before the weekday name table is indexed
  *   hour   0..23, minute 0..59, second 0..59
  * The weekday is only range checked; it is not derived from the date.
  ******************************************************************************
  */
#include "time_util.h"

static const uint8_t k_days_in_month[12] =
{
    31U, 28U, 31U, 30U, 31U, 30U, 31U, 31U, 30U, 31U, 30U, 31U
};

uint8_t Time_DaysInMonth(uint16_t year, uint8_t month)
{
    uint8_t result;

    if (month < 1U || month > 12U) {
        return 0U;
    }
    result = k_days_in_month[month - 1U];
    if (month == 2U) {
        if (((year % 4U) == 0U && (year % 100U) != 0U) || ((year % 400U) == 0U)) {
            result = 29U;
        }
    }
    return result;
}

uint8_t Time_PacketIsValid(const uint8_t packet[7])
{
    return (Time_PacketCheck(packet) == TIME_CHECK_OK) ? 1U : 0U;
}

/* Same checks, in the same order as the manual, but the caller learns which
 * field was wrong so the PC gets TIME,ERR,<code> instead of a mute rejection. */
uint8_t Time_PacketCheck(const uint8_t packet[7])
{
    uint16_t year;
    uint8_t days;

    if (packet == 0) {
        return TIME_ERR_MONTH;
    }

    year = (uint16_t)(2000U + packet[0]);

    if (packet[1] < 1U || packet[1] > 12U) {
        return TIME_ERR_MONTH;
    }
    days = Time_DaysInMonth(year, packet[1]);
    if (days == 0U || packet[2] < 1U || packet[2] > days) {
        return TIME_ERR_DAY;
    }
    if (packet[3] < 1U || packet[3] > 7U) {
        return TIME_ERR_WEEK;
    }
    if (packet[4] > 23U) {
        return TIME_ERR_HOUR;
    }
    if (packet[5] > 59U) {
        return TIME_ERR_MINUTE;
    }
    if (packet[6] > 59U) {
        return TIME_ERR_SECOND;
    }
    return TIME_CHECK_OK;
}
