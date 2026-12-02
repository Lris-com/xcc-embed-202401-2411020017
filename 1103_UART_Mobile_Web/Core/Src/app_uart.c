/**
  ******************************************************************************
  * @file    app_uart.c
  * @brief   USART1 interrupt receive queue.  The byte protocol itself lives in
  *          app_proto.c so that this file only moves bytes.
  *
  *   USART1 IRQ : one byte is stored and the queue write index is published.
  *                Nothing is parsed or printed in interrupt context.
  *   main loop  : App_Task() pops exactly one byte and hands it to
  *                Proto_OnByte(), which answers ACK,<byte> and groups the
  *                seven-byte downlink packet.
  *
  * The queue holds 127 bytes (one slot is kept free to tell "empty" from
  * "full"), so a burst from the PC cannot overrun the main loop.
  ******************************************************************************
  */
#include "app_uart.h"
#include "app_proto.h"
#include "main.h"
#include "usart.h"

#define RXQ_SIZE   128U
#define RXQ_MASK   (RXQ_SIZE - 1U)

static volatile uint8_t  rxq[RXQ_SIZE];
static volatile uint16_t rxq_head;    /* written by the ISR  */
static volatile uint16_t rxq_tail;    /* written by the task */

static uint8_t rx_byte;               /* HAL one-byte reception buffer */

volatile uint32_t uart_bytes     = 0U;
volatile uint32_t uart_errors    = 0U;
volatile uint32_t uart_overflows = 0U;

static uint8_t Queue_Push(uint8_t byte)
{
    uint16_t next = (uint16_t)((rxq_head + 1U) & RXQ_MASK);

    if (next == rxq_tail) {
        return 0U;                    /* full: drop the byte, count it */
    }
    rxq[rxq_head] = byte;
    rxq_head = next;
    return 1U;
}

static uint8_t Queue_Pop(uint8_t *byte)
{
    if (rxq_tail == rxq_head) {
        return 0U;
    }
    *byte = rxq[rxq_tail];
    rxq_tail = (uint16_t)((rxq_tail + 1U) & RXQ_MASK);
    return 1U;
}

void App_UartStart(void)
{
    rxq_head = 0U;
    rxq_tail = 0U;
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
}

/* Interrupt context: enqueue only, never draw on the LCD or wait. */
void App_RxIRQ(uint8_t byte)
{
    if (Queue_Push(byte) == 0U) {
        uart_overflows++;
    }
    HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
}

/* Main loop: exactly one received byte per call (manual section 3). */
void App_Task(void)
{
    uint8_t byte;

    if (Queue_Pop(&byte) == 0U) {
        return;
    }
    uart_bytes++;
    Proto_OnByte(byte);
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        App_RxIRQ(rx_byte);
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1) {
        uart_errors++;
        /* Overrun / framing error: re-arm reception, keep the queue content. */
        HAL_UART_Receive_IT(&huart1, &rx_byte, 1U);
    }
}
