/**
  ******************************************************************************
  * @file    app_uart.h
  * @brief   USART1 interrupt receive queue (transport layer only).
  *
  * The business protocol (ENV / ERR / ACK / TIME) is implemented in
  * app_proto.c.  Keeping the two apart means the USART configuration can be
  * reviewed against CubeMX without touching protocol code.
  ******************************************************************************
  */
#ifndef __APP_UART_H
#define __APP_UART_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Diagnostics, visible in a debug session. */
extern volatile uint32_t uart_bytes;      /* bytes taken out of the queue   */
extern volatile uint32_t uart_errors;     /* HAL error callbacks            */
extern volatile uint32_t uart_overflows;  /* queue full events              */

void App_UartStart(void);
void App_RxIRQ(uint8_t byte);             /* called from HAL RX callback    */
void App_Task(void);                      /* called from the main loop      */

#ifdef __cplusplus
}
#endif

#endif /* __APP_UART_H */
