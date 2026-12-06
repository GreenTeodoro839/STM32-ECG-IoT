#include "drv_l610.h"
#include "cmsis_os2.h"
#include "usart.h"

#include <stdbool.h>
#include <string.h>

#define RX_RING_SIZE 2048U
#define RX_RING_MASK (RX_RING_SIZE - 1U)

static volatile bool s_rx_error;
static volatile bool s_stream_active;
static volatile uint32_t s_rx_head;
static volatile uint32_t s_rx_tail;
static uint8_t s_rx_byte;
static uint8_t s_rx_ring[RX_RING_SIZE];

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
  if (uart == &huart1) {
    s_rx_error = true;
  }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
  if (uart != &huart1 || !s_stream_active) {
    return;
  }
  const uint32_t head = s_rx_head;
  if (head - s_rx_tail < RX_RING_SIZE) {
    s_rx_ring[head & RX_RING_MASK] = s_rx_byte;
    __DMB();
    s_rx_head = head + 1U;
  } else {
    s_rx_error = true;
  }
  if (HAL_UART_Receive_IT(uart, &s_rx_byte, 1U) != HAL_OK) {
    s_rx_error = true;
  }
}

bool Drv_L610_StreamStart(void)
{
  s_stream_active = false;
  if (HAL_UART_AbortReceive(&huart1) != HAL_OK) {
    return false;
  }
  __HAL_UART_CLEAR_OREFLAG(&huart1);
  s_rx_error = false;
  s_rx_head = 0U;
  s_rx_tail = 0U;
  s_stream_active = true;
  if (HAL_UART_Receive_IT(&huart1, &s_rx_byte, 1U) != HAL_OK) {
    s_stream_active = false;
    return false;
  }
  return true;
}

int Drv_L610_StreamRead(uint8_t *out, size_t capacity)
{
  if (!s_stream_active || s_rx_error) {
    return -1;
  }
  uint32_t tail = s_rx_tail;
  const uint32_t head = s_rx_head;
  __DMB();
  size_t count = 0U;
  while (tail != head && count < capacity) {
    out[count++] = s_rx_ring[tail++ & RX_RING_MASK];
  }
  __DMB();
  s_rx_tail = tail;
  return (int)count;
}

bool Drv_L610_StreamWrite(const uint8_t *bytes, uint16_t length)
{
  return s_stream_active && !s_rx_error &&
         HAL_UART_Transmit_IT(&huart1, bytes, length) == HAL_OK;
}

static bool TerminalResult(const char *line, size_t length, const char *success_line,
                           size_t success_length, Drv_L610_AtStatus *status)
{
  if (length != 0U && line[length - 1U] == '\r') {
    --length;
  }
  if ((length == 5U && memcmp(line, "ERROR", 5U) == 0) ||
      (length >= 11U && (memcmp(line, "+CME ERROR:", 11U) == 0 ||
                         memcmp(line, "+CMS ERROR:", 11U) == 0))) {
    *status = DRV_L610_AT_MODULE_ERROR;
    return true;
  }
  if (length == success_length && memcmp(line, success_line, length) == 0) {
    *status = DRV_L610_AT_OK;
    return true;
  }
  if (success_length > 3U && success_line[0] == '+') {
    const size_t tag_length = success_length - 3U;
    if (length >= tag_length + 5U && memcmp(success_line + tag_length, " OK", 3U) == 0 &&
        memcmp(line, success_line, tag_length) == 0 &&
        memcmp(line + tag_length, " ERR:", 5U) == 0) {
      *status = DRV_L610_AT_MODULE_ERROR;
      return true;
    }
  }
  return false;
}

Drv_L610_AtStatus Drv_L610_Exchange(const char *command, const char *success_line,
                                  Drv_L610_Reply *reply, uint32_t timeout_ms)
{
  if (reply == NULL) {
    return DRV_L610_AT_INVALID_ARGUMENT;
  }
  reply->length = 0U;
  reply->data[0] = '\0';
  if (command == NULL || timeout_ms == 0U || timeout_ms == HAL_MAX_DELAY) {
    return DRV_L610_AT_INVALID_ARGUMENT;
  }

  const size_t length = strcspn(command, "\r\n");
  if (length == 0U || length > DRV_L610_COMMAND_CAPACITY || command[length] != '\0') {
    return DRV_L610_AT_INVALID_ARGUMENT;
  }
  if (success_line == NULL) {
    success_line = "OK";
  }
  const size_t success_length = strcspn(success_line, "\r\n");
  if (success_length == 0U || success_length >= DRV_L610_REPLY_CAPACITY ||
      success_line[success_length] != '\0') {
    return DRV_L610_AT_INVALID_ARGUMENT;
  }
  if (s_stream_active || huart1.RxState != HAL_UART_STATE_READY) {
    return DRV_L610_AT_UART_ERROR;
  }
  uint8_t tx[DRV_L610_COMMAND_CAPACITY + 1U];
  memcpy(tx, command, length);
  tx[length] = '\r';

  /* Drop stale input between text transactions and start RX before TX so
   * command echo and immediate responses are captured. */
  __HAL_UART_CLEAR_OREFLAG(&huart1);
  s_rx_error = false;
  if (HAL_UART_Receive_IT(&huart1, (uint8_t *)reply->data, DRV_L610_REPLY_CAPACITY) != HAL_OK) {
    return DRV_L610_AT_UART_ERROR;
  }

  const uint32_t start_ms = HAL_GetTick();
  const HAL_StatusTypeDef tx_status = HAL_UART_Transmit(&huart1, tx, (uint16_t)(length + 1U),
                                                       timeout_ms);
  Drv_L610_AtStatus status = tx_status == HAL_ERROR || tx_status == HAL_BUSY
                             ? DRV_L610_AT_UART_ERROR : DRV_L610_AT_TIMEOUT;
  uint16_t scanned = 0U;
  uint16_t line_start = 0U;
  uint16_t received = 0U;
  const bool kernel_running = osKernelGetState() == osKernelRunning;

  for (;;) {
    /* The HAL ISR stores each byte before it decrements RxXferCount. */
    received = (uint16_t)(DRV_L610_REPLY_CAPACITY - huart1.RxXferCount);
    if (tx_status != HAL_OK || s_rx_error) {
      break;
    }

    while (scanned < received) {
      if (reply->data[scanned++] == '\n') {
        if (TerminalResult(reply->data + line_start, scanned - line_start - 1U,
                           success_line, success_length, &status)) {
          break;
        }
        line_start = scanned;
      }
    }
    if (status != DRV_L610_AT_TIMEOUT) {
      received = scanned;
      break;
    }
    if (received == DRV_L610_REPLY_CAPACITY) {
      status = DRV_L610_AT_TRUNCATED;
      break;
    }
    if (HAL_GetTick() - start_ms >= timeout_ms) {
      break;
    }
    if (kernel_running) {
      osDelay(1U);
    } else {
      HAL_Delay(1U);
    }
  }

  if (HAL_UART_AbortReceive(&huart1) != HAL_OK || s_rx_error) {
    status = DRV_L610_AT_UART_ERROR;
  }
  reply->length = received;
  reply->data[received] = '\0';
  return status;
}
