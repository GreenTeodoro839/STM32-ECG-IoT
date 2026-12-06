#include "drv_eeprom.h"
#include "cmsis_os2.h"
#include "i2c.h"

#define EEPROM_ADDRESS (0x50U << 1U)
#define EEPROM_TIMEOUT_MS 40U
#define EEPROM_WRITE_CYCLE_MS 5U

bool Drv_Eeprom_Read(uint16_t address, void *data, size_t size)
{
  return address < DRV_EEPROM_CAPACITY && size <= DRV_EEPROM_CAPACITY - address &&
         HAL_I2C_Mem_Read(&hi2c2, EEPROM_ADDRESS, address, I2C_MEMADD_SIZE_8BIT,
                          data, (uint16_t)size, EEPROM_TIMEOUT_MS) == HAL_OK;
}

bool Drv_Eeprom_Write(uint16_t address, const void *data, size_t size)
{
  if (address >= DRV_EEPROM_CAPACITY || size > DRV_EEPROM_CAPACITY - address) {
    return false;
  }
  const uint8_t *bytes = data;
  while (size != 0U) {
    size_t count = DRV_EEPROM_PAGE_SIZE - address % DRV_EEPROM_PAGE_SIZE;
    if (count > size) {
      count = size;
    }
    if (HAL_I2C_Mem_Write(&hi2c2, EEPROM_ADDRESS, address, I2C_MEMADD_SIZE_8BIT,
                          (uint8_t *)bytes, (uint16_t)count, EEPROM_TIMEOUT_MS) != HAL_OK) {
      return false;
    }
    if (osKernelGetState() == osKernelRunning) {
      const uint32_t ticks = (osKernelGetTickFreq() * EEPROM_WRITE_CYCLE_MS + 999U) / 1000U;
      osDelay(ticks + 1U);
    } else {
      HAL_Delay(EEPROM_WRITE_CYCLE_MS);
    }
    address += (uint16_t)count;
    bytes += count;
    size -= count;
  }
  return true;
}

uint16_t Drv_Eeprom_Crc(const void *data, size_t size)
{
  const uint8_t *bytes = data;
  uint16_t crc = 0xFFFFU;
  for (size_t i = 0U; i < size; ++i) {
    crc ^= (uint16_t)bytes[i] << 8U;
    for (unsigned bit = 0U; bit < 8U; ++bit) {
      const uint16_t polynomial = (crc & 0x8000U) != 0U ? 0x1021U : 0U;
      crc = (uint16_t)((crc << 1U) ^ polynomial);
    }
  }
  return crc;
}
