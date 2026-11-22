/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "dac.h"
#include "dma.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "app_adc.h"
#include "app_lcd.h"
#include "app_key.h"
#include "app_hr.h"
#include "wave_out.h"
#include "ch455.h"      /* 例程库：数码管显示（CH455_Display 等） */
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
static uint16_t s_hr_shown = 0;   /* 屏上当前显示的心率，变化才重写 */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* 数码管显示心率：第一位(最左)保持灭，后三位显示 bpm。
 * 与 LCD 状态条同语义：0=未测得显示"--"；前导零熄灭（74 -> " 7 4"）。
 * 数码管位号 1~4 对应 CH450 缓冲索引 2~5；写 0 即该位熄灭。 */
static void Seg_ShowHR(uint16_t bpm)
{
  if (bpm == 0)                       /* 未测得：右侧两位摆 "--" */
  {
    CH450_buf_index(3, 0);            /* 第 2 位灭 */
    CH450_buf_index(4, 0x40);         /* 段 g = 横杠 */
    CH450_buf_index(5, 0x40);
    return;
  }
  if (bpm > 999) bpm = 999;
  {
    uint8_t h = (uint8_t)((bpm / 100) % 10);
    uint8_t t = (uint8_t)((bpm / 10) % 10);
    uint8_t u = (uint8_t)(bpm % 10);

    if (h) CH455_Display(2, h); else CH450_buf_index(3, 0);   /* 百位 */
    if (h || t) CH455_Display(3, t); else CH450_buf_index(4, 0); /* 十位 */
    CH455_Display(4, u);                                        /* 个位 */
  }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_SPI5_Init();
  MX_ADC1_Init();
  MX_TIM3_Init();
  MX_USART1_UART_Init();
  MX_DAC_Init();
  MX_TIM6_Init();
  /* USER CODE BEGIN 2 */
  App_LCD_Init();               /* 延时库 + LCD 复位序列 + 清屏为白底 */
  App_LCD_DrawAxes();           /* 白底上画黑坐标轴：t/s、U/V */
  App_LCD_ShowHR(0);            /* 左侧状态条先摆上 "HR -- bpm"，之后只随数值刷新 */

  App_ADC_Start();              /* ADC1 + DMA 循环采样，TIM3 TRGO 1 kHz 触发 */

  App_Key_Init();               /* CH455：两线位操作 + 打开键盘扫描，INT# 下降沿通知 */
  Seg_ShowHR(0);                /* 数码管第一位灭，右侧先摆 "--" */

  WaveOut_Start();  /* DAC 波形输出：启动一次，此后硬件自动循环，不占用 CPU */
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    /* CH455 键盘：例程库 EXTI 回调读键码，这里转成事件入队 */
    App_Key_Task();

    /* 心率检测：同样追着 DMA 走，测得结果写进左侧状态条 */
    App_HR_Task(App_ADC_NewestIndex());
    uint16_t hr = App_HR_GetBPM();
    if (hr != s_hr_shown)
    {
      s_hr_shown = hr;
      App_LCD_ShowHR(hr);
      Seg_ShowHR(hr);           /* 数码管同步：第一位灭，后三位显示心率 */
    }

    /* 实时滚动显示：攒够一帧采样就把整窗曲线左移重画，最新点在最右 */
    App_LCD_PlotLive(App_ADC_NewestIndex());
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 25;
  RCC_OscInitStruct.PLL.PLLN = 360;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Activate the Over-Drive mode
  */
  if (HAL_PWREx_EnableOverDrive() != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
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

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
