#ifndef DRV_L610_TCP_H
#define DRV_L610_TCP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DRV_L610_TCP_MAX_SEND 512U

typedef void (*Drv_L610_TcpReceive)(const uint8_t *bytes, size_t length);

/* Call from the sole USART1 owner. Host must remain valid until disconnection. */
bool Drv_L610_TcpConnect(const char *host, uint16_t port);
/* Advance AT transactions and deliver the hex-mode TCP downlink as bytes. */
void Drv_L610_TcpPoll(Drv_L610_TcpReceive receive);
void Drv_L610_TcpDisconnect(void);
bool Drv_L610_TcpIsConnecting(void);
bool Drv_L610_TcpIsConnected(void);
bool Drv_L610_TcpCanSend(void);
/* Copies the bytes into a modem command. Poll through MIPSEND and MIPPUSH. */
bool Drv_L610_TcpSend(const uint8_t *bytes, size_t length);

#endif
