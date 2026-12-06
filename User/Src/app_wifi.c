#include "app_wifi.h"
#include "app_provision.h"
#include "drv_wifi.h"
#include "stm32f4xx_hal.h"

#define WIFI_DHCP_WAIT_MS 3000U
#define WIFI_STATUS_POLL_MS 200U

/* Debugger snapshot of the startup checks, without a raw station response. */
static struct {
  Drv_WiFi_AtStatus control;
  Drv_WiFi_AtStatus provision;
  Drv_WiFi_AtStatus address;
  Drv_WiFi_AtStatus exit;
  uint8_t ipv4[4];
} s_wifi_station;

void App_WiFi_Init(void)
{
  s_wifi_station.control = Drv_WiFi_Probe();
  if (s_wifi_station.control != DRV_WIFI_AT_REPLY) {
    return;
  }

  const App_Provision *provision = App_Provision_Get();
  if (provision != NULL && provision->wifi_ssid[0]) {
    bool restart_required;
    s_wifi_station.provision = Drv_WiFi_ConfigureStation(provision->wifi_ssid,
                                                        provision->wifi_passphrase, &restart_required);
    if (s_wifi_station.provision == DRV_WIFI_AT_REPLY && restart_required) {
      s_wifi_station.control = Drv_WiFi_Probe();
      if (s_wifi_station.control != DRV_WIFI_AT_REPLY) {
        return;
      }
    }
  }

  const uint32_t address_start = HAL_GetTick();
  for (;;) {
    s_wifi_station.address = Drv_WiFi_GetStationIpv4(s_wifi_station.ipv4);
    if (s_wifi_station.address != DRV_WIFI_AT_NO_ADDRESS ||
        HAL_GetTick() - address_start >= WIFI_DHCP_WAIT_MS) {
      break;
    }
    HAL_Delay(WIFI_STATUS_POLL_MS);
  }
  s_wifi_station.exit = Drv_WiFi_ExitCommandMode();
}
