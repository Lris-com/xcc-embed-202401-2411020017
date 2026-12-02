/**
  ******************************************************************************
  * @file    app_proto.c
  * @brief   Line oriented business protocol, TX ring buffer, sample reporting.
  *
  * Design notes
  * ------------
  * 1. Nothing here blocks.  Uplink text is queued in a 512-byte ring and sent
  *    one byte at a time with HAL_UART_Transmit_IT(); the completion callback
  *    pushes the next byte.  The main loop only formats new lines, so the
  *    clock, the display scan and the sensor keep running even if the PC is
  *    disconnected or stops reading.
  * 2. A line that does not fit into the ring is dropped as a whole and counted
  *    in proto_tx_drops, so the PC never sees a truncated message that would
  *    look like a protocol error.
  * 3. Downlink bytes are processed one per main-loop iteration (App_Task()).
  *    Each byte produces ACK,<byte>; the seventh byte completes a packet that
  *    is validated as a whole before the clock is touched.
  ******************************************************************************
  */
#include "app_proto.h"
#include "app_uart.h"
#include "dht11.h"
#include "time_util.h"
#include "usart.h"
#include <stdio.h>
#include <string.h>

#define TXMASK  (PROTO_TXBUF_SIZE - 1U)

static volatile uint8_t  txbuf[PROTO_TXBUF_SIZE];
static volatile uint16_t tx_head;     /* written by the main loop      */
static volatile uint16_t tx_tail;     /* written by the TX callback    */
static volatile uint8_t  tx_busy;
static uint8_t           tx_byte;     /* HAL sends from this address   */

volatile uint32_t proto_env_count;
volatile uint32_t proto_err_count;
volatile uint32_t proto_time_ok;
volatile uint32_t proto_time_err;
volatile uint32_t proto_probes;
volatile uint32_t proto_ack_count;
volatile uint32_t proto_tx_drops;
volatile uint8_t  proto_ack;
volatile uint8_t  proto_sync_state;
volatile uint8_t  proto_sync_code;
volatile AppTime_t proto_sync_time;

static uint32_t s_uptime_s;         /* 1 Hz counter from TIM6            */
static uint16_t s_env_seq;
static uint8_t  rx_pkt[7];
static uint8_t  rx_pos;
static uint32_t s_last_seq;         /* last DHT11 accepted frame counter  */
static uint32_t s_last_attempts;    /* last DHT11 attempt counter         */

static uint16_t Tx_Used(void)
{
    return (uint16_t)((tx_head + PROTO_TXBUF_SIZE - tx_tail) & TXMASK);
}

static uint16_t Tx_Free(void)
{
    return (uint16_t)(PROTO_TXBUF_SIZE - 1U - Tx_Used());
}

/* Start the next byte if the transmitter is idle.  Safe to call from the
 * main loop and from the TX-complete interrupt. */
static void Tx_Kick(void)
{
    if (tx_busy != 0U || tx_head == tx_tail) {
        return;
    }
    tx_byte = txbuf[tx_tail];
    tx_busy = 1U;
    if (HAL_UART_Transmit_IT(&huart1, &tx_byte, 1U) != HAL_OK) {
        tx_busy = 0U;               /* retried from Proto_Task() */
    }
}

/* Queue one complete line including CRLF; drop it whole if it does not fit. */
static void Proto_Send(const char *line)
{
    uint16_t len = (uint16_t)strlen(line);
    uint16_t i;

    if (Tx_Free() < (uint16_t)(len + 2U)) {
        proto_tx_drops++;
        return;
    }
    for (i = 0U; i < len; i++) {
        txbuf[tx_head] = (uint8_t)line[i];
        tx_head = (uint16_t)((tx_head + 1U) & TXMASK);
    }
    txbuf[tx_head] = (uint8_t)'\r';
    tx_head = (uint16_t)((tx_head + 1U) & TXMASK);
    txbuf[tx_head] = (uint8_t)'\n';
    tx_head = (uint16_t)((tx_head + 1U) & TXMASK);

    Tx_Kick();
}

static void Proto_SendBoot(void)
{
    char line[32];

    (void)snprintf(line, sizeof(line), "BOOT,%s,%lu",
                   PROTO_FW_VERSION, (unsigned long)s_uptime_s);
    Proto_Send(line);
}

/* ST = 0 fresh sample, ST = 1 sensor failed, T/H are the last valid values. */
static void Proto_SendEnv(uint8_t st)
{
    AppTime_t now;
    char line[96];
    int temp = (int)DHT11_TemperatureX10();
    unsigned humi = (unsigned)DHT11_HumidityX10();

    App_ClockGet(&now);
    (void)snprintf(line, sizeof(line),
                   "ENV,%u,%lu,%04u-%02u-%02u,%02u:%02u:%02u,%u,%d,%u,%u",
                   (unsigned)s_env_seq, (unsigned long)s_uptime_s,
                   (unsigned)now.year, (unsigned)now.month, (unsigned)now.day,
                   (unsigned)now.hour, (unsigned)now.minute, (unsigned)now.second,
                   (unsigned)now.week, temp, humi, (unsigned)st);
    Proto_Send(line);
    proto_env_count++;
}

static void Proto_SendErr(uint8_t code)
{
    char line[40];

    (void)snprintf(line, sizeof(line), "ERR,%u,%lu,%u",
                   (unsigned)code, (unsigned long)s_uptime_s,
                   (unsigned)s_env_seq);
    Proto_Send(line);
    proto_err_count++;
}

static void Proto_SendAck(uint8_t b)
{
    char line[16];

    (void)snprintf(line, sizeof(line), "ACK,%u", (unsigned)b);
    Proto_Send(line);
    proto_ack_count++;
}

static void Proto_HandlePacket(void)
{
    uint8_t code = Time_PacketCheck(rx_pkt);
    char line[64];

    if (code == TIME_CHECK_OK) {
        AppTime_t t;

        t.year   = (uint16_t)(2000U + (uint16_t)rx_pkt[0]);
        t.month  = rx_pkt[1];
        t.day    = rx_pkt[2];
        t.week   = rx_pkt[3];
        t.hour   = rx_pkt[4];
        t.minute = rx_pkt[5];
        t.second = rx_pkt[6];

        App_ClockSet(&t);           /* atomic, TIM6 masked inside app_clock.c */
        proto_time_ok++;
        proto_sync_state = PROTO_SYNC_OK;
        proto_sync_code  = TIME_CHECK_OK;
        proto_sync_time  = t;

        (void)snprintf(line, sizeof(line), "TIME,OK,%04u-%02u-%02u,%02u:%02u:%02u,%u",
                       (unsigned)t.year, (unsigned)t.month, (unsigned)t.day,
                       (unsigned)t.hour, (unsigned)t.minute, (unsigned)t.second,
                       (unsigned)t.week);
    } else {
        proto_time_err++;
        proto_sync_state = PROTO_SYNC_REJECT;
        proto_sync_code  = code;
        (void)snprintf(line, sizeof(line), "TIME,ERR,%u", (unsigned)code);
    }
    Proto_Send(line);
}

void Proto_Init(void)
{
    tx_head = 0U;
    tx_tail = 0U;
    tx_busy = 0U;
    rx_pos  = 0U;
    s_uptime_s = 0U;
    s_env_seq  = 0U;

    proto_env_count  = 0U;
    proto_err_count  = 0U;
    proto_time_ok    = 0U;
    proto_time_err   = 0U;
    proto_probes     = 0U;
    proto_ack_count  = 0U;
    proto_tx_drops   = 0U;
    proto_ack        = 0U;
    proto_sync_state = PROTO_SYNC_NONE;
    proto_sync_code  = TIME_CHECK_OK;

    s_last_seq      = dht11_seq;
    s_last_attempts = dht11.attempts;

    Proto_SendBoot();
}

void Proto_Tick1Hz(void)
{
    s_uptime_s++;
}

/* One downlink byte, taken out of the USART receive queue by App_Task(). */
void Proto_OnByte(uint8_t b)
{
    proto_ack = b;
    Proto_SendAck(b);

    if (b == 0xFFU) {
        /* Resynchronisation probe: forget a partial packet, keep the clock. */
        proto_probes++;
        rx_pos = 0U;
        return;
    }

    rx_pkt[rx_pos++] = b;
    if (rx_pos >= 7U) {
        rx_pos = 0U;
        Proto_HandlePacket();
    }
}

void Proto_Task(void)
{
    uint32_t seq = dht11_seq;
    uint32_t att = dht11.attempts;
    uint8_t  st  = dht11.status;

    if (seq != s_last_seq) {
        /* A fresh frame: report it as ENV with ST = 0. */
        s_last_seq      = seq;
        s_last_attempts = att;
        s_env_seq++;
        Proto_SendEnv(0U);
    } else if (att != s_last_attempts) {
        /* The attempt failed (no new frame): report ERR and the held value. */
        s_last_attempts = att;
        if (st != DHT11_OK) {
            Proto_SendErr(st);
            Proto_SendEnv(1U);
        }
    }

    Tx_Kick();
}

void Proto_TxComplete(void)
{
    tx_tail = (uint16_t)((tx_tail + 1U) & TXMASK);
    tx_busy = 0U;
    Tx_Kick();
}

uint32_t Proto_TxPending(void)
{
    return (uint32_t)Tx_Used();
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        Proto_TxComplete();
    }
}
