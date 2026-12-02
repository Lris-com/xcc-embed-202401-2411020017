/**
  ******************************************************************************
  * @file    app_proto.h
  * @brief   Text business protocol on USART1: ENV / ERR / ACK / TIME.
  *
  * This stage of the experiment adds "upload to the PC through the on-board USB
  * serial bridge".  The device keeps working as before (LCD clock, DHT11,
  * TIM6 time base, TIM7 display scan, PE0..PE2 buttons) and additionally
  * reports every sample as one ASCII line.
  *
  * Uplink   (device -> PC), ASCII, '\r\n' terminated, fields separated by ',':
  *
  *   BOOT,<ver>,<up_s>
  *         sent once after reset, so the PC can tell "device restarted" from
  *         "device stopped answering".
  *
  *   ENV,<seq>,<up_s>,<YYYY-MM-DD>,<HH:MM:SS>,<W>,<T>,<H>,<ST>
  *         seq : 0..65535, +1 for every accepted DHT11 frame
  *         up_s: seconds since power-on
  *         T   : temperature x10, signed (236 = 23.6 C)
  *         H   : humidity x10 (451 = 45.1 %RH)
  *         ST  : 0 = this sample is fresh, 1 = sensor failed and T/H are the
  *               last valid values (the PC may show them greyed out)
  *
  *   ERR,<code>,<up_s>,<seq>
  *         code 1 = no response, 2 = pulse width out of range, 3 = checksum.
  *         Sent once per failed attempt, immediately followed by ENV,..,1.
  *
  *   ACK,<byte>
  *         one line per received downlink byte, <byte> in decimal, 0..255.
  *         This replaces the old binary echo, which carried no type and could
  *         not be told apart from ordinary data.
  *
  *   TIME,OK,<YYYY-MM-DD>,<HH:MM:SS>,<W>      seven bytes accepted
  *   TIME,ERR,<code>                          seven bytes rejected
  *         code: 1 month, 2 day, 3 week, 4 hour, 5 minute, 6 second.
  *
  * Downlink (PC -> device), unchanged seven bytes without frame header:
  *   [0] year-2000, [1] month, [2] day, [3] week, [4] hour, [5] minute, [6] sec
  *   A single 0xFF byte is a resynchronisation probe: it discards a partial
  *   packet and is acknowledged like any other byte.  0xFF can never occur in
  *   a legal packet (year <= 99, month <= 12, day <= 31, week <= 7,
  *   hour <= 23, minute/second <= 59), so it is an unambiguous marker.
  ******************************************************************************
  */
#ifndef __APP_PROTO_H
#define __APP_PROTO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "app_clock.h"

#define PROTO_FW_VERSION   "1.0"
#define PROTO_TXBUF_SIZE   512U   /* uplink ring buffer, power of two */

/* Sync result reported by the device and shown on the LCD. */
#define PROTO_SYNC_NONE    0U
#define PROTO_SYNC_OK      1U
#define PROTO_SYNC_REJECT  2U

/* Statistics for the report and the LCD. */
extern volatile uint32_t proto_env_count;   /* ENV lines queued              */
extern volatile uint32_t proto_err_count;   /* ERR lines queued              */
extern volatile uint32_t proto_time_ok;     /* accepted seven-byte packets   */
extern volatile uint32_t proto_time_err;    /* rejected packets              */
extern volatile uint32_t proto_probes;      /* 0xFF probes received          */
extern volatile uint32_t proto_ack_count;   /* ACK lines queued              */
extern volatile uint32_t proto_tx_drops;    /* lines dropped: PC too slow    */
extern volatile uint8_t  proto_ack;         /* last acknowledged byte        */
extern volatile uint8_t  proto_sync_state;  /* PROTO_SYNC_*                 */
extern volatile uint8_t  proto_sync_code;   /* TIME,ERR code when rejected   */
extern volatile AppTime_t proto_sync_time;  /* time accepted by the device   */

void Proto_Init(void);          /* after MX_USART1_UART_Init()               */
void Proto_Task(void);          /* main loop: report new samples, pump TX    */
void Proto_OnByte(uint8_t b);   /* one downlink byte taken from the RX queue */
void Proto_Tick1Hz(void);       /* called from the TIM6 update interrupt     */
void Proto_TxComplete(void);    /* HAL_UART_TxCpltCallback body              */
uint32_t Proto_TxPending(void); /* bytes still waiting in the TX ring        */

#ifdef __cplusplus
}
#endif

#endif /* __APP_PROTO_H */
