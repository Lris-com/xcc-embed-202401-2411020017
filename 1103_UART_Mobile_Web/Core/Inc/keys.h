/**
  ******************************************************************************
  * @file    keys.h
  * @brief   PE0 / PE1 / PE2 push buttons used to adjust hour, minute, second.
  *
  * The buttons are polled from the main loop (no EXTI), pull-up inputs,
  * active low, 20 ms debounce, action on the falling edge.
  ******************************************************************************
  */
#ifndef __KEYS_H
#define __KEYS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

void Keys_Init(void);
void Keys_Task(void);

#ifdef __cplusplus
}
#endif

#endif /* __KEYS_H */
