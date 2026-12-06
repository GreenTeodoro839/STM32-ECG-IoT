#include "drv_wifi.h"
#include "cmsis_os2.h"
#include "usart.h"

#include <stdio.h>
#include <string.h>

#define WIFI_REPLY_QUIET_MS 25U
#define WIFI_RESET_HOLD_MS 50U
#define WIFI_BOOT_SETTLE_MS 1200U
#define WIFI_CONTROL_TIMEOUT_MS 800U
#define WIFI_SSID_MAX_BYTES 32U
#define WIFI_PASSPHRASE_MAX_BYTES 63U

static const char s_ok[] = "OK\r\n";
static const char s_dhcp_prefix[] = "OK\r\nDHCP,";

/* The extra byte distinguishes a full-size reply from a truncated reply. */
static uint8_t s_rx_dma[DRV_WIFI_REPLY_CAPACITY + 1U];

/* Inspect the outcome and raw HC-25 reply in the debugger after startup. */
static struct {
  Drv_WiFi_AtStatus status;
  Drv_WiFi_Reply reply;
} s_wifi_probe;

static void EraseBytes(void *buffer, size_t size)
{
  volatile uint8_t *byte = buffer;
  while (size != 0U) {
    *byte++ = 0U;
    --size;
  }
}

static void WaitMs(uint32_t ms)
{
  if (osKernelGetState() == osKernelRunning) {
    const uint32_t ticks = (osKernelGetTickFreq() * ms + 999U) / 1000U;
    osDelay(ticks + 1U);
  } else {
    HAL_Delay(ms);
  }
}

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
  EraseBytes(s_rx_dma, sizeof(s_rx_dma));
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

Drv_WiFi_AtStatus Drv_WiFi_Probe(void)
{
  HAL_GPIO_WritePin(GPIOF, GPIO_PIN_8, GPIO_PIN_RESET);
  WaitMs(WIFI_RESET_HOLD_MS);
  HAL_GPIO_WritePin(GPIOF, GPIO_PIN_8, GPIO_PIN_SET);
  WaitMs(WIFI_BOOT_SETTLE_MS);
  s_wifi_probe.status = Drv_WiFi_EnterCommandMode(&s_wifi_probe.reply);
  return s_wifi_probe.status;
}

static Drv_WiFi_AtStatus ExpectReply(const char *command, const char *expected)
{
  Drv_WiFi_Reply reply;
  Drv_WiFi_AtStatus status = Drv_WiFi_Exchange(command, &reply, WIFI_CONTROL_TIMEOUT_MS);
  const size_t expected_length = strlen(expected);
  if (status == DRV_WIFI_AT_REPLY &&
      (reply.length != expected_length || memcmp(reply.data, expected, expected_length) != 0)) {
    status = DRV_WIFI_AT_UNEXPECTED_REPLY;
  }
  EraseBytes(&reply, sizeof(reply));
  return status;
}

Drv_WiFi_AtStatus Drv_WiFi_ExitCommandMode(void)
{
  return ExpectReply("AT+ENTM", "OK\r\nEXITED LOCAL CONTROL MODE\r\n");
}

static bool ValidArgument(const char *value, size_t min_length, size_t max_length)
{
  if (value == NULL) {
    return false;
  }
  size_t length = 0U;
  while (value[length] != '\0') {
    const uint8_t byte = (uint8_t)value[length];
    if (length == max_length || byte < 0x20U || byte == 0x7FU || byte == ',') {
      return false;
    }
    ++length;
  }
  return length >= min_length;
}

static Drv_WiFi_AtStatus UpdateSetting(const char *query, const char *setting,
                                      const char *value, bool dhcp, bool *changed)
{
  Drv_WiFi_Reply reply;
  Drv_WiFi_AtStatus status = Drv_WiFi_Exchange(query, &reply, WIFI_CONTROL_TIMEOUT_MS);
  bool matches = false;
  if (status == DRV_WIFI_AT_REPLY) {
    const size_t value_length = strlen(value);
    const char *body = reply.data + sizeof(s_ok) - 1U;
    matches = strncmp(reply.data, s_ok, sizeof(s_ok) - 1U) == 0 &&
              strncmp(body, value, value_length) == 0 &&
              (dhcp || strcmp(body + value_length, "\r\n") == 0);
  }
  EraseBytes(&reply, sizeof(reply));
  if (status == DRV_WIFI_AT_REPLY && !matches) {
    status = ExpectReply(setting, s_ok);
    *changed = *changed || status == DRV_WIFI_AT_REPLY;
  }
  return status;
}

Drv_WiFi_AtStatus Drv_WiFi_ConfigureStation(const char *ssid, const char *passphrase,
                                         bool *restart_required)
{
  if (restart_required == NULL) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }
  *restart_required = false;
  if (!ValidArgument(ssid, 1U, WIFI_SSID_MAX_BYTES) ||
      !ValidArgument(passphrase, 8U, WIFI_PASSPHRASE_MAX_BYTES)) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }

  char station[sizeof("AT+WSTA=,") + WIFI_SSID_MAX_BYTES + WIFI_PASSPHRASE_MAX_BYTES];
  (void)snprintf(station, sizeof(station), "AT+WSTA=%s,%s", ssid, passphrase);
  Drv_WiFi_AtStatus status = UpdateSetting("AT+WMODE", "AT+WMODE=STA", "WMODE=STA", false,
                                          restart_required);
  if (status == DRV_WIFI_AT_REPLY) {
    status = UpdateSetting("AT+WSTA", station, station + 3U, false, restart_required);
  }
  EraseBytes(station, sizeof(station));
  if (status == DRV_WIFI_AT_REPLY) {
    status = UpdateSetting("AT+WANN", "AT+WANN=DHCP", "DHCP,", true, restart_required);
  }
  if (*restart_required) {
    WaitMs(100U);
  }
  return status;
}

static bool ParseIpv4(const char *text, uint8_t address[4])
{
  for (size_t i = 0U; i < 4U; ++i) {
    unsigned int value = 0U;
    unsigned int digits = 0U;
    while (*text >= '0' && *text <= '9' && digits < 3U) {
      value = value * 10U + (unsigned int)(*text++ - '0');
      ++digits;
    }
    if (digits == 0U || value > 255U || (i < 3U && *text++ != '.')) {
      return false;
    }
    address[i] = (uint8_t)value;
  }
  return strcmp(text, "\r\n") == 0;
}

Drv_WiFi_AtStatus Drv_WiFi_GetStationIpv4(uint8_t ipv4[4])
{
  if (ipv4 == NULL) {
    return DRV_WIFI_AT_INVALID_ARGUMENT;
  }
  memset(ipv4, 0, 4U);

  Drv_WiFi_Reply reply;
  Drv_WiFi_AtStatus status = Drv_WiFi_Exchange("AT+WSLK", &reply, WIFI_CONTROL_TIMEOUT_MS);
  static const char linked[] = "OK\r\nSta Mode ApInfo:";
  /* HC-25 includes the saved credentials in WSLK. Keep only the link result. */
  const bool link_up = strncmp(reply.data, linked, sizeof(linked) - 1U) == 0;
  EraseBytes(&reply, sizeof(reply));
  if (status != DRV_WIFI_AT_REPLY) {
    return status;
  }
  if (!link_up) {
    return DRV_WIFI_AT_NO_ADDRESS;
  }

  status = Drv_WiFi_Exchange("AT+WANN", &reply, WIFI_CONTROL_TIMEOUT_MS);
  if (status != DRV_WIFI_AT_REPLY) {
    return status;
  }
  uint8_t address[4];
  if (strncmp(reply.data, s_dhcp_prefix, sizeof(s_dhcp_prefix) - 1U) != 0 ||
      !ParseIpv4(reply.data + sizeof(s_dhcp_prefix) - 1U, address)) {
    return DRV_WIFI_AT_UNEXPECTED_REPLY;
  }
  if (address[0] == 0U) {
    return DRV_WIFI_AT_NO_ADDRESS;
  }
  if (address[0] == 127U || address[0] >= 224U) {
    return DRV_WIFI_AT_UNEXPECTED_REPLY;
  }
  memcpy(ipv4, address, sizeof(address));
  return DRV_WIFI_AT_REPLY;
}
