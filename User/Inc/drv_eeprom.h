#ifndef DRV_EEPROM_H
#define DRV_EEPROM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DRV_EEPROM_CAPACITY 256U
#define DRV_EEPROM_PAGE_SIZE 8U

/* Call from the I2C2 owner, or before starting the scheduler. */
bool Drv_Eeprom_Read(uint16_t address, void *data, size_t size);
bool Drv_Eeprom_Write(uint16_t address, const void *data, size_t size);
uint16_t Drv_Eeprom_Crc(const void *data, size_t size);

#endif
