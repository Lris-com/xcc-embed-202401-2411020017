/**
  ******************************************************************************
  * @file    app_ui.c
  * @brief   Screen layout and partial refresh.
  *
  * Only the fields that changed are redrawn:
  *   - the time when the one-second tick updated it,
  *   - the date row when a new packet changed it (row cleared first),
  *   - temperature / humidity / status after a new DHT11 frame.
  * Nothing here is called from an interrupt.
  ******************************************************************************
  */
#include "app_ui.h"
#include "app_clock.h"
#include "app_uart.h"
#include "app_proto.h"
#include "dht11.h"
#include "lcd.h"
#include <stdio.h>

#define TITLE_Y      24U
#define TIME_X       80U
#define TIME_Y       64U
#define TIME_BAND_Y1 58U
#define TIME_BAND_Y2 96U
#define DATE_Y       100U
#define DATE_Y2      116U
#define TEMP_Y       120U
#define HUMI_Y       144U
#define LINK_Y       176U
#define SYNC_Y       192U
#define STATUS_Y     208U

static uint32_t s_last_clock_version;
static uint32_t s_last_dht_seq;
static uint8_t  s_last_status;
static uint8_t  s_date_valid;
static uint16_t s_last_year;
static uint8_t  s_last_month;
static uint8_t  s_last_day;
static uint8_t  s_last_week;
static uint32_t s_last_env_count;
static uint8_t  s_last_sync_state;
static uint8_t  s_last_sync_code;

static void Ui_DrawTime(const AppTime_t *t)
{
    char text[12];

    (void)snprintf(text, sizeof(text), "%02u:%02u:%02u",
                   (unsigned)t->hour, (unsigned)t->minute, (unsigned)t->second);
    LCD_ShowString(TIME_X, TIME_Y, text, LCD_SIZE32, LCD_RED, LCD_GREEN);
}

static void Ui_DrawDate(const AppTime_t *t)
{
    char text[32];

    /* Clear the whole row first: a shorter weekday (MONDAY after WEDNESDAY)
     * must not leave old characters behind. */
    LCD_Fill(0U, DATE_Y, LCD_WIDTH, DATE_Y2, LCD_WHITE);
    (void)snprintf(text, sizeof(text), "%04u-%02u-%02u %s",
                   (unsigned)t->year, (unsigned)t->month, (unsigned)t->day,
                   App_ClockWeekName(t->week));
    LCD_ShowStringCentered(0U, LCD_WIDTH, DATE_Y, text, LCD_SIZE16, LCD_BLUE, LCD_WHITE);
}

static void Ui_DrawTemperature(void)
{
    char text[24];
    int16_t value;
    uint16_t magnitude;
    char sign = ' ';

    if (dht11.valid != 0U) {
        value = DHT11_TemperatureX10();
        if (value < 0) {
            sign = '-';
            magnitude = (uint16_t)(-value);
        } else {
            magnitude = (uint16_t)value;
        }
        (void)snprintf(text, sizeof(text), "TEMP: %c%u.%u C",
                       sign, (unsigned)(magnitude / 10U), (unsigned)(magnitude % 10U));
    } else {
        (void)snprintf(text, sizeof(text), "TEMP: --.- C");
    }

    LCD_Fill(0U, TEMP_Y, LCD_WIDTH, (uint16_t)(TEMP_Y + 23U), LCD_BLUE);
    LCD_ShowString(16U, TEMP_Y, text, LCD_SIZE24, LCD_WHITE, LCD_BLUE);
}

static void Ui_DrawHumidity(void)
{
    char text[24];
    uint16_t value;

    if (dht11.valid != 0U) {
        value = DHT11_HumidityX10();
        (void)snprintf(text, sizeof(text), "HUMI: %u.%u %%RH",
                       (unsigned)(value / 10U), (unsigned)(value % 10U));
    } else {
        (void)snprintf(text, sizeof(text), "HUMI: --.- %%RH");
    }

    LCD_Fill(0U, HUMI_Y, LCD_WIDTH, (uint16_t)(HUMI_Y + 23U), LCD_BLUE);
    LCD_ShowString(16U, HUMI_Y, text, LCD_SIZE24, LCD_WHITE, LCD_BLUE);
}

static void Ui_DrawStatus(void)
{
    char text[32];
    const char *detail;

    if (dht11.valid == 0U && dht11.attempts == 0U) {
        detail = "WAIT";
    } else {
        switch (dht11.status) {
        case DHT11_OK:          detail = "OK";      break;
        case DHT11_ERR_TIMEOUT: detail = "TIMEOUT"; break;
        case DHT11_ERR_WIDTH:   detail = "WIDTH";   break;
        case DHT11_ERR_SUM:     detail = "SUM";     break;
        default:                detail = "?";       break;
        }
    }
    (void)snprintf(text, sizeof(text), "DHT11: %s", detail);

    LCD_Fill(0U, STATUS_Y, LCD_WIDTH, (uint16_t)(STATUS_Y + 16U), LCD_BLUE);
    LCD_ShowString(16U, STATUS_Y, text, LCD_SIZE16, LCD_WHITE, LCD_BLUE);
}

static void Ui_DrawLink(void)
{
    char text[24];

    (void)snprintf(text, sizeof(text), "UPLINK %lu pkt",
                   (unsigned long)proto_env_count);
    LCD_Fill(0U, LINK_Y, LCD_WIDTH, (uint16_t)(LINK_Y + 16U), LCD_BLUE);
    LCD_ShowString(16U, LINK_Y, text, LCD_SIZE16, LCD_CYAN, LCD_BLUE);
}

/* The sync line is the local proof that the PC's seven bytes were validated:
 * "SYNC OK hh:mm:ss" only appears after TIME,OK, i.e. after the whole packet
 * passed the range check. */
static void Ui_DrawSync(void)
{
    char text[32];

    if (proto_sync_state == PROTO_SYNC_OK) {
        AppTime_t t = proto_sync_time;

        (void)snprintf(text, sizeof(text), "SYNC OK %02u:%02u:%02u",
                       (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second);
    } else if (proto_sync_state == PROTO_SYNC_REJECT) {
        (void)snprintf(text, sizeof(text), "SYNC REJ %u",
                       (unsigned)proto_sync_code);
    } else {
        (void)snprintf(text, sizeof(text), "SYNC ---");
    }
    LCD_Fill(0U, SYNC_Y, LCD_WIDTH, (uint16_t)(SYNC_Y + 16U), LCD_BLUE);
    LCD_ShowString(16U, SYNC_Y, text, LCD_SIZE16, LCD_YELLOW, LCD_BLUE);
}

void Ui_Init(void)
{
    AppTime_t now;

    LCD_Clear(LCD_WHITE);
    /* Lower part of the screen: blue background. */
    LCD_Fill(0U, 120U, LCD_WIDTH, LCD_HEIGHT, LCD_BLUE);
    /* Green band behind the large time. */
    LCD_Fill(0U, TIME_BAND_Y1, LCD_WIDTH, TIME_BAND_Y2, LCD_GREEN);

    LCD_ShowStringCentered(0U, LCD_WIDTH, TITLE_Y,
                           "DHT11 Monitor + Web Uplink",
                           LCD_SIZE16, LCD_BLUE, LCD_WHITE);

    App_ClockGet(&now);
    Ui_DrawTime(&now);
    Ui_DrawDate(&now);
    Ui_DrawTemperature();
    Ui_DrawHumidity();
    Ui_DrawStatus();
    Ui_DrawLink();
    Ui_DrawSync();

    s_last_clock_version = g_clock_version;
    s_last_dht_seq       = dht11_seq;
    s_last_status        = dht11.status;
    s_last_env_count     = proto_env_count;
    s_last_sync_state    = proto_sync_state;
    s_last_sync_code     = proto_sync_code;
    s_date_valid         = 1U;
    s_last_year          = now.year;
    s_last_month         = now.month;
    s_last_day           = now.day;
    s_last_week          = now.week;
}

void Ui_Task(void)
{
    AppTime_t now;
    uint32_t version;

    App_ClockGet(&now);
    version = g_clock_version;

    if (version != s_last_clock_version) {
        s_last_clock_version = version;
        Ui_DrawTime(&now);

        if (s_date_valid == 0U ||
            now.year != s_last_year || now.month != s_last_month ||
            now.day != s_last_day || now.week != s_last_week ||
            g_date_fresh != 0U) {
            Ui_DrawDate(&now);
            s_date_valid = 1U;
            s_last_year  = now.year;
            s_last_month = now.month;
            s_last_day   = now.day;
            s_last_week  = now.week;
            g_date_fresh = 0U;
        }
    }

    if (dht11_seq != s_last_dht_seq || dht11.status != s_last_status) {
        s_last_dht_seq = dht11_seq;
        s_last_status  = dht11.status;
        Ui_DrawTemperature();
        Ui_DrawHumidity();
        Ui_DrawStatus();
    }

    if (proto_env_count != s_last_env_count ||
        proto_sync_state != s_last_sync_state ||
        proto_sync_code != s_last_sync_code) {
        s_last_env_count  = proto_env_count;
        s_last_sync_state = proto_sync_state;
        s_last_sync_code  = proto_sync_code;
        Ui_DrawLink();
        Ui_DrawSync();
    }
}
