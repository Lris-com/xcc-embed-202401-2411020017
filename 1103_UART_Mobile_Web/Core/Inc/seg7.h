/**
  ******************************************************************************
  * @file    seg7.h
  * @brief   Six-digit 7-segment display on FSMC NE3, scanned by TIM7 at 1 kHz.
  ******************************************************************************
  */
#ifndef __SEG7_H
#define __SEG7_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

void Seg7_Init(void);
void Seg7_SetTime(uint8_t hour, uint8_t minute, uint8_t second);
void Seg7_Scan1ms(void);     /* called from the TIM7 update interrupt */

#ifdef __cplusplus
}
#endif

#endif /* __SEG7_H */
