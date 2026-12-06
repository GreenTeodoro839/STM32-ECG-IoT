#include "app_cfg.h"
#include "app_provision.h"
#include "drv_eeprom.h"
#include "i2c.h"

#include <math.h>
#include <string.h>

#define CFG_MAGIC 0x3243U
#define EEPROM_FIRST_COPY APP_PROVISION_RECORD_SIZE
#define EEPROM_SECOND_COPY (EEPROM_FIRST_COPY + sizeof(ConfigRecord))
#define I2C2_SCL GPIO_PIN_4
#define I2C2_SDA GPIO_PIN_5

typedef struct {
  uint32_t cfg_ver;
  uint32_t boot_counter;
  float temp_high;
  float temp_low;
  float humi_high;
  uint16_t magic;
  uint16_t generation;
  uint8_t thr_low;
  uint8_t thr_high;
  uint8_t notch_50hz;
  uint8_t fall_sens;
  uint8_t net_policy;
  uint8_t reserved;
  uint16_t crc;
} ConfigRecord;

typedef struct {
  uint32_t magic;
  uint32_t cfg_ver;
  uint32_t boot_counter;
  uint8_t thr_low;
  uint8_t thr_high;
  uint8_t notch_50hz;
  uint8_t fall_sens;
  uint8_t net_policy;
  uint8_t generation[3];
  float temp_high;
  float temp_low;
  float humi_high;
  char identity[52];
  uint16_t crc;
} LegacyRecord;

_Static_assert(sizeof(ConfigRecord) == 32U && offsetof(ConfigRecord, crc) == 30U &&
               EEPROM_FIRST_COPY % DRV_EEPROM_PAGE_SIZE == 0U &&
               EEPROM_SECOND_COPY + sizeof(ConfigRecord) == DRV_EEPROM_CAPACITY,
               "Invalid EEPROM configuration layout");
_Static_assert(offsetof(LegacyRecord, crc) == 84U, "Invalid legacy configuration layout");

static const app_config_t s_defaults = {
  .thr_low = 50U,
  .thr_high = 120U,
  .notch_50hz = 1U,
  .fall_sens = 1U,
  .temp_high = 32.0f,
  .temp_low = 14.0f,
  .humi_high = 80.0f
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

static bool ValidFields(const app_config_t *config)
{
  return config->thr_low > 0U && config->thr_high > config->thr_low &&
         config->notch_50hz <= 1U && config->fall_sens <= 2U && config->net_policy <= 2U &&
         isfinite(config->temp_low) && isfinite(config->temp_high) &&
         config->temp_high > config->temp_low &&
         config->humi_high >= 0.0f && config->humi_high <= 100.0f;
}

#define CONFIG_VALUES(record)   { .cfg_ver = (record).cfg_ver, .boot_counter = (record).boot_counter,     .temp_high = (record).temp_high, .temp_low = (record).temp_low,     .humi_high = (record).humi_high, .thr_low = (record).thr_low,     .thr_high = (record).thr_high, .notch_50hz = (record).notch_50hz,     .fall_sens = (record).fall_sens, .net_policy = (record).net_policy }

static bool ReadConfig(uint16_t address, app_config_t *config, uint16_t *generation, bool *valid)
{
  *valid = false;
  ConfigRecord record;
  if (!Drv_Eeprom_Read(address, &record, sizeof(record))) {
    return false;
  }
  if (record.magic == CFG_MAGIC && record.crc == Drv_Eeprom_Crc(&record, offsetof(ConfigRecord, crc))) {
    const app_config_t values = CONFIG_VALUES(record);
    *config = values;
    *generation = record.generation;
    *valid = ValidFields(config);
  }
  return true;
}

static bool LoadLegacy(app_config_t *config)
{
  bool all_read = true;
  bool found = false;
  uint32_t newest = 0U;
  for (uint16_t address = 0U; address <= 0x60U; address += 0x60U) {
    LegacyRecord record;
    if (!Drv_Eeprom_Read(address, &record, offsetof(LegacyRecord, crc) + sizeof(record.crc))) {
      all_read = false;
      continue;
    }
    const app_config_t values = CONFIG_VALUES(record);
    if (record.magic != 0x45434731UL ||
        record.crc != Drv_Eeprom_Crc(&record, offsetof(LegacyRecord, crc)) || !ValidFields(&values)) {
      continue;
    }
    const uint32_t generation = record.generation[0] | ((uint32_t)record.generation[1] << 8U) |
                                ((uint32_t)record.generation[2] << 16U);
    const uint32_t distance = (generation - newest) & 0xFFFFFFU;
    if (!found || (distance != 0U && distance < 0x800000U)) {
      *config = values;
      newest = generation;
      found = true;
    }
  }
  return all_read;
}

static bool LoadLatest(app_config_t *latest, uint16_t *next_address, uint16_t *generation)
{
  app_config_t first, second;
  uint16_t first_generation = 0U, second_generation = 0U;
  bool first_valid, second_valid;
  const bool first_read = ReadConfig(EEPROM_FIRST_COPY, &first, &first_generation, &first_valid);
  const bool second_read = ReadConfig(EEPROM_SECOND_COPY, &second, &second_generation, &second_valid);
  const uint16_t distance = (uint16_t)(second_generation - first_generation);

  *latest = s_defaults;
  *next_address = EEPROM_FIRST_COPY;
  *generation = 0U;
  if (first_valid && (!second_valid || distance == 0U || distance >= 0x8000U)) {
    *latest = first;
    *next_address = EEPROM_SECOND_COPY;
    *generation = first_generation;
  } else if (second_valid) {
    *latest = second;
    *generation = second_generation;
  } else {
    return first_read && second_read && LoadLegacy(latest);
  }
  return first_read && second_read;
}

static bool StoreCopy(uint16_t address, uint16_t generation, const app_config_t *config)
{
  ConfigRecord record = CONFIG_VALUES(*config);
  record.magic = CFG_MAGIC;
  record.generation = generation;
  record.crc = Drv_Eeprom_Crc(&record, offsetof(ConfigRecord, crc));

  ConfigRecord readback;
  return Drv_Eeprom_Write(address, &record, sizeof(record)) &&
         Drv_Eeprom_Read(address, &readback, sizeof(readback)) &&
         memcmp(&record, &readback, sizeof(record)) == 0;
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
  uint16_t next_address, generation;
  const bool can_write = LoadLatest(&s_config, &next_address, &generation);
  s_config.boot_counter++;
  MakeBootId(s_config.boot_counter);
  const bool saved = can_write && StoreCopy(next_address, generation + 1U, &s_config);
  (void)App_Provision_Init();
  return saved;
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
  uint16_t next_address, generation;
  if (!LoadLatest(&latest, &next_address, &generation)) {
    return false;
  }

  app_config_t updated = *config;
  updated.boot_counter = s_config.boot_counter;
  /* The bus may have recovered after an incomplete scan at boot. */
  if (latest.boot_counter > updated.boot_counter) {
    updated.boot_counter = latest.boot_counter + 1U;
  }
  if (!StoreCopy(next_address, generation + 1U, &updated)) {
    return false;
  }

  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  s_config = updated;
  __set_PRIMASK(primask);
  return true;
}
