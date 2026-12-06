#ifndef APP_PROVISION_H
#define APP_PROVISION_H

#include <stdbool.h>
#include <stdint.h>

#define APP_PROVISION_RECORD_SIZE 192U

typedef struct {
  const char *gateway_host;
  const char *gateway_device_id;
  const char *gateway_token;
  const char *wifi_ssid;
  const char *wifi_passphrase;
  const char *iotda_host;
  const char *iotda_device_id;
  const char *iotda_secret;
  uint16_t gateway_port;
  uint16_t iotda_port;
} App_Provision;

/* Load before starting the scheduler. The snapshot is then read-only. */
bool App_Provision_Init(void);
const App_Provision *App_Provision_Get(void);

#endif
