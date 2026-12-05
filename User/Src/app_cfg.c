#include "app_cfg.h"
#include "cmsis_os2.h"
#include "i2c.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#ifndef APP_CFG_DEFAULT_DEVICE_TOKEN
#define APP_CFG_DEFAULT_DEVICE_TOKEN ""
#endif

#define CFG_MAGIC 0x45434731UL
#define CFG_CRC_OFFSET offsetof(app_config_t, crc16)
#define CFG_RECORD_BYTES (CFG_CRC_OFFSET + sizeof(uint16_t))
#define CFG_GENERATION_MASK 0xFFFFFFU
#define EEPROM_SECOND_COPY 0x60U
#define EEPROM_ADDRESS (0x50U << 1U)
#define EEPROM_PAGE_BYTES 8U
#define EEPROM_TIMEOUT_MS 30U
#define EEPROM_WRITE_CYCLE_MS 5U
#define I2C2_SCL GPIO_PIN_4
#define I2C2_SDA GPIO_PIN_5

_Static_assert(CFG_CRC_OFFSET == 84U, "Unexpected EEPROM record layout");
_Static_assert(CFG_RECORD_BYTES <= EEPROM_SECOND_COPY &&
               EEPROM_SECOND_COPY + CFG_RECORD_BYTES <= 256U &&
               EEPROM_SECOND_COPY % EEPROM_PAGE_BYTES == 0U,
               "Invalid EEPROM copy layout");

static const app_config_t s_defaults = {
  .magic = CFG_MAGIC,
  .thr_low = 50U,
  .thr_high = 120U,
  .notch_50hz = 1U,
  .fall_sens = 1U,
  .temp_high = 32.0f,
  .temp_low = 14.0f,
  .humi_high = 80.0f,
  .device_id = "ecg-01",
  .device_token = APP_CFG_DEFAULT_DEVICE_TOKEN
};
static app_config_t s_config;
static char s_boot_id[] = "boot-00000000";

void App_Config_RecoverI2C2(void)
{
  GPIO_InitTypeDef pins = {
    .Pin = I2C2_SCL | I2C2_SDA,
    .Mode = GPIO_MODE_OUTPUT_OD,
    .Pull = GPIO_PULLUP,
    .Speed = GPIO_SPEED_FREQ_LOW
  };
  __HAL_RCC_GPIOH_CLK_ENABLE();
  HAL_GPIO_WritePin(GPIOH, pins.Pin, GPIO_PIN_SET);
  HAL_GPIO_Init(GPIOH, &pins);
  HAL_Delay(1U);

  if (HAL_GPIO_ReadPin(GPIOH, I2C2_SDA) == GPIO_PIN_SET) {
    return;
  }

  for (uint32_t pulse = 0; pulse < 9U; pulse++) {
    if (HAL_GPIO_ReadPin(GPIOH, I2C2_SCL) == GPIO_PIN_RESET) {
      return;
    }
    HAL_GPIO_WritePin(GPIOH, I2C2_SCL, GPIO_PIN_RESET);
    HAL_Delay(1U);
    HAL_GPIO_WritePin(GPIOH, I2C2_SCL, GPIO_PIN_SET);
    HAL_Delay(1U);
    if (HAL_GPIO_ReadPin(GPIOH, I2C2_SDA) == GPIO_PIN_SET) {
      break;
    }
  }

  /* STOP: release SDA while SCL is high. CubeMX switches both pins to AF. */
  HAL_GPIO_WritePin(GPIOH, I2C2_SCL, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOH, I2C2_SDA, GPIO_PIN_RESET);
  HAL_Delay(1U);
  HAL_GPIO_WritePin(GPIOH, I2C2_SCL, GPIO_PIN_SET);
  HAL_Delay(1U);
  HAL_GPIO_WritePin(GPIOH, I2C2_SDA, GPIO_PIN_SET);
  HAL_Delay(1U);
}

static uint16_t ConfigCrc(const app_config_t *config)
{
  const uint8_t *bytes = (const uint8_t *)config;
  uint16_t crc = 0xFFFFU;
  for (size_t index = 0; index < CFG_CRC_OFFSET; index++) {
    crc ^= (uint16_t)bytes[index] << 8U;
    for (uint32_t bit = 0; bit < 8U; bit++) {
      uint16_t polynomial = (crc & 0x8000U) != 0U ? 0x1021U : 0U;
      crc = (uint16_t)((crc << 1U) ^ polynomial);
    }
  }
  return crc;
}

static bool ValidFields(const app_config_t *config)
{
  return config->thr_low > 0U && config->thr_high > config->thr_low &&
         config->notch_50hz <= 1U && config->fall_sens <= 2U && config->net_policy <= 2U &&
         isfinite(config->temp_low) && isfinite(config->temp_high) &&
         config->temp_high > config->temp_low &&
         config->humi_high >= 0.0f && config->humi_high <= 100.0f && config->device_id[0] != '\0';
}

static uint32_t Generation(const app_config_t *config)
{
  return config->reserved[0] | ((uint32_t)config->reserved[1] << 8U) |
         ((uint32_t)config->reserved[2] << 16U);
}

static bool IsNewer(const app_config_t *first, const app_config_t *second)
{
  uint32_t distance = (Generation(first) - Generation(second)) & CFG_GENERATION_MASK;
  return distance != 0U && distance <= CFG_GENERATION_MASK / 2U;
}

static bool ReadCopy(uint16_t address, app_config_t *config)
{
  return HAL_I2C_Mem_Read(&hi2c2, EEPROM_ADDRESS, address, I2C_MEMADD_SIZE_8BIT,
                          (uint8_t *)config, CFG_RECORD_BYTES, EEPROM_TIMEOUT_MS) == HAL_OK;
}

static bool ValidCopy(const app_config_t *config)
{
  return config->magic == CFG_MAGIC && config->crc16 == ConfigCrc(config) && ValidFields(config);
}

static bool LoadLatest(app_config_t *latest, uint16_t *next_address)
{
  app_config_t first = {0};
  app_config_t second = {0};
  bool read_first = ReadCopy(0U, &first);
  bool read_second = ReadCopy(EEPROM_SECOND_COPY, &second);
  bool valid_first = read_first && ValidCopy(&first);
  bool valid_second = read_second && ValidCopy(&second);

  *next_address = 0U;
  *latest = s_defaults;
  if (valid_first && (!valid_second || !IsNewer(&second, &first))) {
    *latest = first;
    *next_address = EEPROM_SECOND_COPY;
  } else if (valid_second) {
    *latest = second;
  }

  /* A failed read does not establish that a page is safe to overwrite. */
  return read_first && read_second;
}

static void WaitForPageWrite(void)
{
  if (osKernelGetState() == osKernelRunning) {
    uint32_t ticks = (osKernelGetTickFreq() * EEPROM_WRITE_CYCLE_MS + 999U) / 1000U;
    osDelay(ticks + 1U);
  } else {
    HAL_Delay(EEPROM_WRITE_CYCLE_MS);
  }
}

static bool StoreCopy(uint16_t address, uint32_t generation, app_config_t *config)
{
  config->magic = CFG_MAGIC;
  config->reserved[0] = (uint8_t)generation;
  config->reserved[1] = (uint8_t)(generation >> 8U);
  config->reserved[2] = (uint8_t)(generation >> 16U);
  config->crc16 = ConfigCrc(config);
  uint8_t *bytes = (uint8_t *)config;

  /* Both copy addresses are page-aligned. Write the page with the CRC last. */
  for (uint16_t offset = 0U; offset < CFG_RECORD_BYTES; offset += EEPROM_PAGE_BYTES) {
    uint16_t size = CFG_RECORD_BYTES - offset;
    if (size > EEPROM_PAGE_BYTES) {
      size = EEPROM_PAGE_BYTES;
    }
    if (HAL_I2C_Mem_Write(&hi2c2, EEPROM_ADDRESS, address + offset, I2C_MEMADD_SIZE_8BIT,
                          bytes + offset, size, EEPROM_TIMEOUT_MS) != HAL_OK) {
      return false;
    }
    WaitForPageWrite();
  }

  app_config_t readback;
  return ReadCopy(address, &readback) &&
         memcmp(config, &readback, CFG_RECORD_BYTES) == 0;
}

static void MakeBootId(uint32_t counter)
{
  const uint32_t uid[] = { HAL_GetUIDw0(), HAL_GetUIDw1(), HAL_GetUIDw2() };
  const uint8_t *bytes = (const uint8_t *)uid;
  uint32_t hash = 2166136261U;
  for (size_t index = 0U; index < sizeof(uid); index++) {
    hash = (hash ^ bytes[index]) * 16777619U;
  }
  uint32_t id = hash + counter;
  const char hex[] = "0123456789abcdef";
  for (uint32_t digit = 0U; digit < 8U; digit++) {
    s_boot_id[5U + digit] = hex[(id >> (28U - 4U * digit)) & 0xFU];
  }
}

bool App_Config_Init(void)
{
  uint16_t next_address;
  bool can_write = LoadLatest(&s_config, &next_address);
  s_config.boot_counter++;
  s_config.crc16 = ConfigCrc(&s_config);
  MakeBootId(s_config.boot_counter);
  return can_write && StoreCopy(next_address, Generation(&s_config) + 1U, &s_config);
}

void App_Config_GetSnapshot(app_config_t *out)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  *out = s_config;
  __set_PRIMASK(primask);
}

const char *App_Config_GetBootId(void)
{
  return s_boot_id;
}

bool App_Config_Save(const app_config_t *config)
{
  if (config == NULL || !ValidFields(config)) {
    return false;
  }

  app_config_t latest;
  uint16_t next_address;
  if (!LoadLatest(&latest, &next_address)) {
    return false;
  }

  app_config_t updated = *config;
  updated.boot_counter = s_config.boot_counter;
  /* The bus may have recovered after an incomplete scan at boot. */
  if (latest.boot_counter > updated.boot_counter) {
    updated.boot_counter = latest.boot_counter + 1U;
  }
  if (!StoreCopy(next_address, Generation(&latest) + 1U, &updated)) {
    return false;
  }

  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  s_config = updated;
  __set_PRIMASK(primask);
  return true;
}
