/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : USART clock + DHT11 monitor, STM32F407ZET6, Keil MDK-ARM.
  *
  * Experiment: Chapter 11 (USART + LCD clock) integrated with Chapter 17
  * (DHT11) using the asynchronous, interrupt driven sensor adaptation.
  *
  *   USART1  PA9/PA10, 115200 8N1 : 7-byte time protocol, one ACK per byte
  *   TIM6   1 Hz                  : software clock
  *   TIM7   1 kHz                 : 7-segment scan
  *   PC13   DHT11                 : EXTI + DWT pulse capture
  *   PE0/PE1/PE2                  : hour / minute / second buttons
  *   FSMC NE4 / NE3               : LCD / 7-segment latch
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "gpio.h"
#include "fsmc.h"
#include "tim.h"
#include "usart.h"

/* USER CODE BEGIN Includes */
#include "lcd.h"
#include "app_clock.h"
#include "app_uart.h"
#include "app_proto.h"
#include "app_ui.h"
#include "seg7.h"
#include "keys.h"
#include "dht11.h"
/* USER CODE END Includes */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
static uint32_t s_seg_version;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
/* USER CODE END PFP */

/* USER CODE BEGIN 0 */
/* USER CODE END 0 */

int main(void)
{
  /* USER CODE BEGIN 1 */
  /* USER CODE END 1 */

  HAL_Init();

  /* HSE 8 MHz -> PLL -> SYSCLK 168 MHz, APB1 42 MHz (timer clock 84 MHz) */
  SystemClock_Config();

  MX_GPIO_Init();
  MX_FSMC_Init();
  MX_TIM6_Init();
  MX_TIM7_Init();
  MX_USART1_UART_Init();

  /* USER CODE BEGIN 2 */
  App_ClockInit();
  Seg7_Init();
  Keys_Init();
  DHT11_Init();
  LCD_Init();
  Ui_Init();

  /* Start the 1 Hz clock and the 1 kHz display scan. */
  HAL_TIM_Base_Start_IT(&htim6);
  HAL_TIM_Base_Start_IT(&htim7);

  /* Arm the first USART1 reception; the callback re-arms itself. */
  App_UartStart();
  Proto_Init();      /* TX ring, counters, BOOT line */

  s_seg_version = g_clock_version;
  Seg7_SetTime(9U, 41U, 33U);
  /* USER CODE END 2 */

  while (1)
  {
    /* USER CODE BEGIN WHILE */
    App_Task();        /* one received byte per iteration   */
    Proto_Task();      /* one ENV/ERR line per sample       */
    DHT11_Task();      /* non-blocking sensor state machine */
    Keys_Task();       /* debounced PE0/PE1/PE2 */
    Ui_Task();         /* redraw only what changed */

    if (g_clock_version != s_seg_version)
    {
      AppTime_t now;
      App_ClockGet(&now);
      Seg7_SetTime(now.hour, now.minute, now.second);
      s_seg_version = g_clock_version;
    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration: HSE 8 MHz, SYSCLK 168 MHz.
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;      /* 8 MHz / 4 = 2 MHz VCO input   */
  RCC_OscInitStruct.PLL.PLLN = 168;    /* 2 MHz * 168 = 336 MHz VCO     */
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;  /* 168 MHz              */
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                              | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
/**
  * @brief  TIM6 update -> software clock, TIM7 update -> display scan.
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    App_ClockTick1Hz();
    Proto_Tick1Hz();
  }
  else if (htim->Instance == TIM7)
  {
    Seg7_Scan1ms();
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  (void)file;
  (void)line;
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
