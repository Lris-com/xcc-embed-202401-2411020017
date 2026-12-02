/**
  ******************************************************************************
  * @file    app_ui.h
  * @brief   LCD layout and partial refresh for the clock / DHT11 monitor.
  *
  * Layout (landscape 320 x 240, origin top-left):
  *   y = 24   title "USART Clock + DHT11 Monitor" 16 px, blue on white
  *   y = 64   time 32 px, red on green band
  *   y = 100  date + weekday 16 px, blue on white, centred
  *   y = 120  temperature 24 px, white on blue
  *   y = 144  humidity    24 px, white on blue
  *   y = 208  DHT11 status 16 px, white on blue
  ******************************************************************************
  */
#ifndef __APP_UI_H
#define __APP_UI_H

#ifdef __cplusplus
extern "C" {
#endif

void Ui_Init(void);
void Ui_Task(void);

#ifdef __cplusplus
}
#endif

#endif /* __APP_UI_H */
