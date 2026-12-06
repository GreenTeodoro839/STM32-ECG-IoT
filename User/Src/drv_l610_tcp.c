#include "drv_l610_tcp.h"
#include "drv_l610.h"
#include "usart.h"

#include <stdio.h>
#include <string.h>

#define COMMAND_TIMEOUT_MS 2000U
#define PDP_TIMEOUT_MS 60000U
#define OPEN_TIMEOUT_MS 30000U
#define RX_HEX_BYTES 2048U
#define SEND_PREFIX "AT+MIPSEND=1,\""

typedef enum {
  TCP_DOWN,
  TCP_CLOSE,
  TCP_PDP_QUERY,
  TCP_PDP_ACTIVATE,
  TCP_OPEN,
  TCP_READY,
  TCP_SEND,
  TCP_PUSH
} TcpState;

static struct {
  TcpState state;
  const char *host;
  uint16_t port;
  uint32_t deadline;
  bool got_ok;
  bool got_result;
  size_t length;
  bool line_overflow;
  char line[2U * RX_HEX_BYTES + 48U];
  uint8_t decoded[RX_HEX_BYTES];
  char command[sizeof(SEND_PREFIX) + 2U * DRV_L610_TCP_MAX_SEND + 2U];
} s_tcp;

static bool StartsWith(const char *text, const char *prefix)
{
  return strncmp(text, prefix, strlen(prefix)) == 0;
}

static const char *SkipSpaces(const char *text)
{
  while (*text == ' ') {
    ++text;
  }
  return text;
}

static int HexNibble(char ch)
{
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  return -1;
}

static void BeginCommand(TcpState state, size_t length, uint32_t timeout)
{
  s_tcp.got_ok = false;
  s_tcp.got_result = false;
  s_tcp.deadline = HAL_GetTick() + timeout;
  s_tcp.state = TCP_DOWN;
  if (length < sizeof(s_tcp.command) &&
      Drv_L610_StreamWrite((const uint8_t *)s_tcp.command, (uint16_t)length)) {
    s_tcp.state = state;
  }
}

static void TextCommand(TcpState state, const char *command, uint32_t timeout)
{
  const size_t length = strlen(command);
  memcpy(s_tcp.command, command, length);
  BeginCommand(state, length, timeout);
}

bool Drv_L610_TcpConnect(const char *host, uint16_t port)
{
  const size_t length = strlen(host);
  if (s_tcp.state != TCP_DOWN || length == 0U || length > 253U || port == 0U ||
      strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") != length) {
    return false;
  }
  if (!Drv_L610_StreamStart()) {
    return false;
  }
  s_tcp.host = host;
  s_tcp.port = port;
  s_tcp.length = 0U;
  s_tcp.line_overflow = false;
  /* Recover socket 1 if an MCU reset left it open at the modem. */
  TextCommand(TCP_CLOSE, "AT+MIPCLOSE=1\r", COMMAND_TIMEOUT_MS);
  return s_tcp.state == TCP_CLOSE;
}

bool Drv_L610_TcpIsConnecting(void)
{
  return s_tcp.state >= TCP_CLOSE && s_tcp.state <= TCP_OPEN;
}

bool Drv_L610_TcpIsConnected(void)
{
  return s_tcp.state >= TCP_READY;
}

bool Drv_L610_TcpCanSend(void)
{
  return s_tcp.state == TCP_READY;
}

void Drv_L610_TcpDisconnect(void)
{
  /* The next connect attempt closes socket 1 before using it again. */
  s_tcp.state = TCP_DOWN;
}

bool Drv_L610_TcpSend(const uint8_t *bytes, size_t length)
{
  if (!Drv_L610_TcpCanSend() || length == 0U || length > DRV_L610_TCP_MAX_SEND) {
    return false;
  }
  static const char hex[] = "0123456789ABCDEF";
  size_t offset = sizeof(SEND_PREFIX) - 1U;
  memcpy(s_tcp.command, SEND_PREFIX, offset);
  for (size_t i = 0U; i < length; ++i) {
    s_tcp.command[offset++] = hex[bytes[i] >> 4];
    s_tcp.command[offset++] = hex[bytes[i] & 0x0FU];
  }
  s_tcp.command[offset++] = '"';
  s_tcp.command[offset++] = '\r';
  BeginCommand(TCP_SEND, offset, COMMAND_TIMEOUT_MS);
  return s_tcp.state == TCP_SEND;
}

static bool ReceiveHex(const char *data, Drv_L610_TcpReceive receive)
{
  /* Socket 1 has a firmware/config-dependent middle field (0 in the
   * verified hex mode). The third field contains the TCP bytes in hex. */
  const char *hex = strchr(data, ',');
  if (hex == NULL) {
    return false;
  }
  hex = SkipSpaces(hex + 1);
  const bool quoted = *hex == '"';
  if (quoted) {
    ++hex;
  }
  size_t count = 0U;
  while (*hex != '\0' && (!quoted || *hex != '"')) {
    const int high = HexNibble(*hex++);
    const int low = HexNibble(*hex);
    if (high < 0 || low < 0 || count == sizeof(s_tcp.decoded)) {
      return false;
    }
    ++hex;
    s_tcp.decoded[count++] = (uint8_t)((high << 4) | low);
  }
  if (quoted && (*hex != '"' || *SkipSpaces(hex + 1) != '\0')) {
    return false;
  }
  if (count != 0U) {
    receive(s_tcp.decoded, count);
  }
  return true;
}

static void HandleLine(const char *line, Drv_L610_TcpReceive receive)
{
  if (strcmp(line, "OK") == 0) {
    s_tcp.got_ok = true;
    return;
  }
  if (strcmp(line, "ERROR") == 0 || StartsWith(line, "+CME ERROR:") ||
      StartsWith(line, "+CMS ERROR:")) {
    /* Already-closed sockets can report ERROR to MIPCLOSE. */
    if (s_tcp.state == TCP_CLOSE) {
      s_tcp.got_ok = true;
    } else {
      Drv_L610_TcpDisconnect();
    }
    return;
  }

  const char *colon = strchr(line, ':');
  if (colon == NULL) {
    return;
  }
  const char *value = SkipSpaces(colon + 1);
  if (StartsWith(line, "+MIPCALL:")) {
    if (s_tcp.state == TCP_PDP_QUERY) {
      s_tcp.got_result = StartsWith(value, "1,");
    } else if (s_tcp.state == TCP_PDP_ACTIVATE) {
      /* Activation returns the assigned IP, while the query returns 1,IP. */
      s_tcp.got_result = strchr(value, '.') != NULL || StartsWith(value, "1,");
      if (strcmp(value, "0") == 0) {
        Drv_L610_TcpDisconnect();
      }
    } else if (Drv_L610_TcpIsConnected() && strcmp(value, "0") == 0) {
      Drv_L610_TcpDisconnect();
    }
    return;
  }
  if (!StartsWith(value, "1,")) {
    return;
  }
  value = SkipSpaces(value + 2);
  if (StartsWith(line, "+MIPOPEN:") && s_tcp.state == TCP_OPEN) {
    s_tcp.got_result = strcmp(value, "1") == 0;
    if (!s_tcp.got_result) {
      Drv_L610_TcpDisconnect();
    }
  } else if (StartsWith(line, "+MIPSEND:") && s_tcp.state == TCP_SEND) {
    s_tcp.got_result = StartsWith(value, "0,");
    if (!s_tcp.got_result) {
      Drv_L610_TcpDisconnect();
    }
  } else if (StartsWith(line, "+MIPPUSH:") && s_tcp.state == TCP_PUSH) {
    s_tcp.got_result = strcmp(value, "0") == 0;
    if (!s_tcp.got_result) {
      Drv_L610_TcpDisconnect();
    }
  } else if (Drv_L610_TcpIsConnected()) {
    if (StartsWith(line, "+MIPCLOSE:") ||
        (StartsWith(line, "+MIPRTCP:") && !ReceiveHex(value, receive))) {
      Drv_L610_TcpDisconnect();
    }
  }
}

static void ReadSerial(Drv_L610_TcpReceive receive)
{
  uint8_t chunk[128];
  /* Bound work per poll, even if the modem continuously fills the UART. */
  for (unsigned i = 0U; i < 16U; ++i) {
    const int count = Drv_L610_StreamRead(chunk, sizeof(chunk));
    if (count <= 0) {
      if (count < 0) {
        Drv_L610_TcpDisconnect();
      }
      return;
    }
    for (int j = 0; j < count; ++j) {
      const char ch = (char)chunk[j];
      if (ch == '\n') {
        if (s_tcp.line_overflow) {
          Drv_L610_TcpDisconnect();
        } else {
          if (s_tcp.length != 0U && s_tcp.line[s_tcp.length - 1U] == '\r') {
            --s_tcp.length;
          }
          s_tcp.line[s_tcp.length] = '\0';
          HandleLine(s_tcp.line, receive);
        }
        s_tcp.length = 0U;
        s_tcp.line_overflow = false;
        if (s_tcp.state == TCP_DOWN) {
          return;
        }
      } else if (s_tcp.length < sizeof(s_tcp.line) - 1U) {
        s_tcp.line[s_tcp.length++] = ch;
      } else {
        s_tcp.line_overflow = true;
      }
    }
  }
}

static void OpenSocket(void)
{
  const int length = snprintf(s_tcp.command, sizeof(s_tcp.command),
                              "AT+MIPOPEN=1,,\"%s\",%u,0\r", s_tcp.host, (unsigned)s_tcp.port);
  if (length < 0 || (size_t)length >= sizeof(s_tcp.command)) {
    Drv_L610_TcpDisconnect();
    return;
  }
  BeginCommand(TCP_OPEN, (size_t)length, OPEN_TIMEOUT_MS);
}

void Drv_L610_TcpPoll(Drv_L610_TcpReceive receive)
{
  if (s_tcp.state == TCP_DOWN) {
    return;
  }
  ReadSerial(receive);
  if (s_tcp.state == TCP_DOWN || s_tcp.state == TCP_READY) {
    return;
  }
  if ((int32_t)(HAL_GetTick() - s_tcp.deadline) >= 0) {
    Drv_L610_TcpDisconnect();
    return;
  }
  if (!s_tcp.got_ok) {
    return;
  }

  switch (s_tcp.state) {
    case TCP_CLOSE:
      TextCommand(TCP_PDP_QUERY, "AT+MIPCALL?\r", COMMAND_TIMEOUT_MS);
      break;
    case TCP_PDP_QUERY:
      if (s_tcp.got_result) {
        OpenSocket();
      } else {
        TextCommand(TCP_PDP_ACTIVATE, "AT+MIPCALL=1\r", PDP_TIMEOUT_MS);
      }
      break;
    case TCP_PDP_ACTIVATE:
      if (s_tcp.got_result) {
        OpenSocket();
      }
      break;
    case TCP_OPEN:
    case TCP_PUSH:
      if (s_tcp.got_result) {
        s_tcp.state = TCP_READY;
      }
      break;
    case TCP_SEND:
      if (s_tcp.got_result) {
        TextCommand(TCP_PUSH, "AT+MIPPUSH=1\r", COMMAND_TIMEOUT_MS);
      }
      break;
    default:
      break;
  }
}
