#include "app_provision.h"
#include "drv_eeprom.h"

#include <string.h>

#define FIELD_COUNT 8U
#define LENGTH_OFFSET 6U
#define DATA_OFFSET (LENGTH_OFFSET + FIELD_COUNT)
#define CRC_OFFSET (APP_PROVISION_RECORD_SIZE - 2U)

static App_Provision s_config;
static bool s_loaded;
static char s_strings[CRC_OFFSET - DATA_OFFSET + FIELD_COUNT];

static uint16_t Read16(const uint8_t *bytes)
{
  return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8U));
}

bool App_Provision_Init(void)
{
  uint8_t record[APP_PROVISION_RECORD_SIZE];
  s_loaded = false;
  if (!Drv_Eeprom_Read(0U, record, sizeof(record)) || record[0] != 'P' || record[1] != '1' ||
      Read16(record + CRC_OFFSET) != Drv_Eeprom_Crc(record, CRC_OFFSET)) {
    return false;
  }

  const char **fields[FIELD_COUNT] = {
    &s_config.gateway_host, &s_config.gateway_device_id, &s_config.gateway_token,
    &s_config.wifi_ssid, &s_config.wifi_passphrase, &s_config.iotda_host,
    &s_config.iotda_device_id, &s_config.iotda_secret,
  };
  size_t offset = DATA_OFFSET;
  char *out = s_strings;
  for (size_t i = 0U; i < FIELD_COUNT; ++i) {
    const size_t length = record[LENGTH_OFFSET + i];
    if (length > CRC_OFFSET - offset || memchr(record + offset, '\0', length) != NULL) {
      return false;
    }
    *fields[i] = out;
    memcpy(out, record + offset, length);
    out[length] = '\0';
    out += length + 1U;
    offset += length;
  }
  s_config.gateway_port = Read16(record + 2U);
  s_config.iotda_port = Read16(record + 4U);
  s_loaded = true;
  return true;
}

const App_Provision *App_Provision_Get(void)
{
  return s_loaded ? &s_config : NULL;
}
