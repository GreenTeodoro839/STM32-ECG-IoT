#ifndef DRV_L610_H
#define DRV_L610_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DRV_L610_COMMAND_CAPACITY 256U
#define DRV_L610_REPLY_CAPACITY 256U

typedef enum {
  DRV_L610_AT_OK = 0,
  DRV_L610_AT_MODULE_ERROR,
  DRV_L610_AT_TIMEOUT,
  DRV_L610_AT_TRUNCATED,
  DRV_L610_AT_UART_ERROR,
  DRV_L610_AT_INVALID_ARGUMENT
} Drv_L610_AtStatus;

typedef struct {
  uint16_t length;
  char data[DRV_L610_REPLY_CAPACITY + 1U];
} Drv_L610_Reply;

/* Call from the sole USART1 owner after MX_USART1_UART_Init(), with interrupts
 * enabled. Supply one NUL-terminated AT command without CR/LF. The driver
 * appends CR; timeout_ms is the total time budget for transmit and response.
 * Use NULL for the standard OK line, or supply an exact success line without
 * CR/LF, such as "+HMCON OK". The reply contains raw text through the terminal
 * result (or a partial response on failure), plus a trailing NUL.
 * Interleaved URCs can be present. Commands such as MIPOPEN also report their
 * outcome later via a URC and require a continuous receive path. After a
 * timeout, allow any pending result to arrive before sending another command. */
Drv_L610_AtStatus Drv_L610_Exchange(const char *command, const char *success_line,
                                  Drv_L610_Reply *reply, uint32_t timeout_ms);

/* Continuous UART mode, used by the TCP driver. The USART1 owner also polls
 * the stream and keeps a TX buffer valid until the modem replies. */
bool Drv_L610_StreamStart(void);
int Drv_L610_StreamRead(uint8_t *out, size_t capacity);
bool Drv_L610_StreamWrite(const uint8_t *bytes, uint16_t length);

#endif
