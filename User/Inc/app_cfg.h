#ifndef APP_CFG_H
#define APP_CFG_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint32_t cfg_ver;
  uint32_t boot_counter;
  float temp_high;
  float temp_low;
  float humi_high;
  uint8_t thr_low;
  uint8_t thr_high;
  uint8_t notch_50hz;
  uint8_t fall_sens;    /* 0 = low, 1 = medium, 2 = high */
  uint8_t net_policy;   /* 0 = auto, 1 = WiFi only, 2 = 4G only */
} app_config_t;

/* Release a slave holding SDA low before CubeMX configures I2C2. */
void App_Config_RecoverI2C2(void);
/* Call after MX_I2C2_Init(), before starting the scheduler. Returns true once
 * the incremented boot counter is saved and verified. RAM config is available
 * even on failure. */
bool App_Config_Init(void);

/* Task-safe copy. The caller provides non-null output storage. */
void App_Config_GetSnapshot(app_config_t *out);
const char *App_Config_GetBootId(void);
/* Call from the I2C2 owner task. Only publishes a valid configuration after
 * EEPROM write and readback succeed. The boot ID stays fixed until reset. */
bool App_Config_Save(const app_config_t *config);

#endif
