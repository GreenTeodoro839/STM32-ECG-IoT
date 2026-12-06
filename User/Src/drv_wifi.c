#include "drv_wifi.h"
#include "cmsis_os2.h"
#include "usart.h"

#include <string.h>

#define WIFI_REPLY_QUIET_MS 25U
#define WIFI_RESET_HOLD_MS 50U
#define WIFI_BOOT_SETTLE_MS 1200U
#define WIFI_CONTROL_TIMEOUT_MS 800U

/* The extra byte distinguishes a full-size reply from a truncated reply. */
static uint8_t s_rx_dma[DRV_WIFI_REPLY_CAPACITY + 1U];

/* Inspect the outcome and raw HC-25 reply in the debugger after startup. */
static struct {
  Drv_WiFi_AtStatus status;
  Drv_WiFi_Reply reply;
} s_wifi_probe;

Drv_WiFi_AtStatus Drv_WiFi_Exchange(const char *command, Drv_WiFi_Reply *reply,
                                  uint32_t timeout_ms)
{
  if (reply == NULL) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }
  reply->length = 0U;
  reply->data[0] = '\0';
  if (command == NULL || timeout_ms == 0U || timeout_ms == HAL_MAX_DELAY) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }

  const size_t command_length = strlen(command);
  if (command_length == 0U || command_length > UINT16_MAX) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }

  DMA_HandleTypeDef *const dma = huart7.hdmarx;
  if (dma == NULL || dma->Init.Mode != DMA_NORMAL ||
      HAL_UART_Receive_DMA(&huart7, s_rx_dma, sizeof(s_rx_dma)) != HAL_OK) {
    return DRV_WIFI_AT_UART_ERROR;
  }
  __HAL_DMA_DISABLE_IT(dma, DMA_IT_HT);

  const uint32_t start_ms = HAL_GetTick();
  const HAL_StatusTypeDef tx = HAL_UART_Transmit(&huart7, (const uint8_t *)command,
                                                (uint16_t)command_length, timeout_ms);
  Drv_WiFi_AtStatus status = DRV_WIFI_AT_TIMEOUT;
  if (tx == HAL_OK) {
    const osKernelState_t kernel_state = osKernelGetState();
    uint32_t last_byte_ms = HAL_GetTick();
    uint32_t length = 0U;
    for (;;) {
      const uint32_t received = sizeof(s_rx_dma) - __HAL_DMA_GET_COUNTER(dma);
      const uint32_t now_ms = HAL_GetTick();
      if (received == sizeof(s_rx_dma)) {
        break;
      }
      if (HAL_UART_GetError(&huart7) != HAL_UART_ERROR_NONE ||
          huart7.RxState != HAL_UART_STATE_BUSY_RX) {
        status = DRV_WIFI_AT_UART_ERROR;
        break;
      }
      if (received != length) {
        length = received;
        last_byte_ms = now_ms;
      } else if (length != 0U && now_ms - last_byte_ms >= WIFI_REPLY_QUIET_MS) {
        status = DRV_WIFI_AT_REPLY;
        break;
      }
      if (now_ms - start_ms >= timeout_ms) {
        break;
      }
      if (kernel_state == osKernelRunning) {
        osDelay(1U);
      } else {
        HAL_Delay(1U);
      }
    }
  } else if (tx != HAL_TIMEOUT) {
    status = DRV_WIFI_AT_UART_ERROR;
  }

  if (HAL_UART_AbortReceive(&huart7) != HAL_OK) {
    return DRV_WIFI_AT_UART_ERROR;
  }
  uint32_t received = sizeof(s_rx_dma) - __HAL_DMA_GET_COUNTER(dma);
  if (received > DRV_WIFI_REPLY_CAPACITY) {
    received = DRV_WIFI_REPLY_CAPACITY;
    status = DRV_WIFI_AT_TRUNCATED;
  }
  if (HAL_UART_GetError(&huart7) != HAL_UART_ERROR_NONE) {
    status = DRV_WIFI_AT_UART_ERROR;
  }
  memcpy(reply->data, s_rx_dma, received);
  reply->length = (uint16_t)received;
  reply->data[received] = '\0';
  return status;
}

Drv_WiFi_AtStatus Drv_WiFi_EnterCommandMode(Drv_WiFi_Reply *reply)
{
  static const char confirmation[] = "ENTERED LOCAL CONTROL MODE\r\n";
  const Drv_WiFi_AtStatus status = Drv_WiFi_Exchange("+++", reply, WIFI_CONTROL_TIMEOUT_MS);
  if (status == DRV_WIFI_AT_REPLY &&
      (reply->length != sizeof(confirmation) - 1U ||
       memcmp(reply->data, confirmation, sizeof(confirmation) - 1U) != 0)) {
    return DRV_WIFI_AT_UNEXPECTED_REPLY;
  }
  return status;
}

void Drv_WiFi_Probe(void)
{
  HAL_GPIO_WritePin(GPIOF, GPIO_PIN_8, GPIO_PIN_RESET);
  HAL_Delay(WIFI_RESET_HOLD_MS);
  HAL_GPIO_WritePin(GPIOF, GPIO_PIN_8, GPIO_PIN_SET);
  HAL_Delay(WIFI_BOOT_SETTLE_MS);
  s_wifi_probe.status = Drv_WiFi_EnterCommandMode(&s_wifi_probe.reply);
}
