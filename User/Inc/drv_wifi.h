#ifndef DRV_WIFI_H
#define DRV_WIFI_H

#include <stdbool.h>
#include <stdint.h>

#define DRV_WIFI_REPLY_CAPACITY 256U

typedef enum {
  DRV_WIFI_AT_NOT_RUN = 0,
  DRV_WIFI_AT_REPLY,
  DRV_WIFI_AT_TIMEOUT,
  DRV_WIFI_AT_TRUNCATED,
  DRV_WIFI_AT_UART_ERROR,
  DRV_WIFI_AT_INVALID_ARGUMENT,
  DRV_WIFI_AT_UNEXPECTED_REPLY,
  DRV_WIFI_AT_NO_ADDRESS
} Drv_WiFi_AtStatus;

typedef struct {
  uint16_t length;
  char data[DRV_WIFI_REPLY_CAPACITY + 1U];
} Drv_WiFi_Reply;

/* Call after MX_UART7_Init() from the sole UART7 owner, outside interrupts.
 * Sends command exactly as supplied, including any CR/LF. A reply is a burst
 * of raw bytes, with a NUL appended for inspection. It may contain module
 * errors, echo, or notifications. Partial bytes are retained on timeout. */
Drv_WiFi_AtStatus Drv_WiFi_Exchange(const char *command, Drv_WiFi_Reply *reply,
                                  uint32_t timeout_ms);

/* After at least one second of UART7 TX silence, request HC-25 local control
 * mode. DRV_WIFI_AT_REPLY means the module returned the expected confirmation. */
Drv_WiFi_AtStatus Drv_WiFi_EnterCommandMode(Drv_WiFi_Reply *reply);

/* Call from the UART7 owner after GPIO and UART initialization. Restarts the
 * module with PF8 and leaves it in local control mode on success. */
Drv_WiFi_AtStatus Drv_WiFi_Probe(void);
Drv_WiFi_AtStatus Drv_WiFi_ExitCommandMode(void);

/* Local control mode is required for these operations. ConfigureStation saves
 * a WPA/WPA2 passphrase and DHCP station settings. On success, restart the
 * module if restart_required is true. An unchanged configuration is reused. */
Drv_WiFi_AtStatus Drv_WiFi_ConfigureStation(const char *ssid, const char *passphrase,
                                         bool *restart_required);

/* An address is returned only when the station link is up and DHCP has
 * assigned an IPv4 address. Otherwise all four octets are cleared. */
Drv_WiFi_AtStatus Drv_WiFi_GetStationIpv4(uint8_t ipv4[4]);

#endif
