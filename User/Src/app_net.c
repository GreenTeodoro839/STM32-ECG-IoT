#include "app_net.h"
#include "app_cfg.h"
#include "app_provision.h"
#include "cmsis_os2.h"
#include "drv_l610_tcp.h"
#include "drv_sdram.h"
#include "main.h"
#include "net_proto.h"

#include <stdio.h>
#include <string.h>

#define RETRY_MS 5000U
#define HELLO_TIMEOUT_MS 5000U
#define PING_INTERVAL_MS 2000U
#define PONG_TIMEOUT_MS 3000U
#define NET_POLICY_WIFI_ONLY 1U

typedef enum {
  NET_DISABLED,
  NET_RETRY,
  NET_CONNECTING,
  NET_WAIT_HELLO,
  NET_ONLINE
} NetState;

static struct {
  NetState state;
  uint32_t deadline;
  uint32_t next_seq;
  uint32_t ping_seq;
  uint32_t ping_tick;
  uint32_t last_pong;
  volatile uint32_t rtt_ms; /* Inspect the most recent matching PONG in the debugger. */
  bool ping_pending;
  NetProto_Parser parser;
} s_net;

static bool Expired(uint32_t now, uint32_t deadline)
{
  return (int32_t)(now - deadline) >= 0;
}

static void Retry(uint32_t now)
{
  Drv_L610_TcpDisconnect();
  NetProto_Reset(&s_net.parser);
  s_net.ping_pending = false;
  s_net.state = NET_RETRY;
  s_net.deadline = now + RETRY_MS;
}

/* Decode the gateway's flat HELLO_ACK JSON object, including whitespace and
 * key order variants. The other v1 fields are unsigned integer timestamps,
 * configuration versions and block sequences. */
static const uint8_t *SkipSpace(const uint8_t *p, const uint8_t *end)
{
  while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    ++p;
  }
  return p;
}

static bool HelloAccepted(const uint8_t *p, size_t length)
{
  const uint8_t *end = p + length;
  p = SkipSpace(p, end);
  if (p == end || *p++ != '{') {
    return false;
  }

  bool have_ok = false;
  bool accepted = false;
  for (;;) {
    p = SkipSpace(p, end);
    if (p == end || *p++ != '"') {
      return false;
    }
    const uint8_t *key = p;
    while (p < end && *p >= ' ' && *p != '"' && *p != '\\') {
      ++p;
    }
    if (p == end || *p != '"') {
      return false;
    }
    const bool is_ok = p - key == 2 && memcmp(key, "ok", 2U) == 0;
    p = SkipSpace(p + 1, end);
    if (p == end || *p++ != ':') {
      return false;
    }
    p = SkipSpace(p, end);
    if (is_ok) {
      if (have_ok) {
        return false;
      }
      have_ok = true;
      if (end - p >= 4 && memcmp(p, "true", 4U) == 0) {
        accepted = true;
        p += 4;
      } else if (end - p >= 5 && memcmp(p, "false", 5U) == 0) {
        p += 5;
      } else {
        return false;
      }
    } else {
      if (p == end || *p < '0' || *p > '9') {
        return false;
      }
      const bool zero = *p == '0';
      ++p;
      while (!zero && p < end && *p >= '0' && *p <= '9') {
        ++p;
      }
    }
    p = SkipSpace(p, end);
    if (p == end) {
      return false;
    }
    if (*p == '}') {
      return accepted && SkipSpace(p + 1, end) == end;
    }
    if (*p++ != ',') {
      return false;
    }
  }
}

static void ReceiveFrame(const NetProto_Frame *frame, void *context)
{
  (void)context;
  const uint32_t now = HAL_GetTick();
  if (s_net.state == NET_WAIT_HELLO && frame->type == NET_PROTO_HELLO_ACK &&
      !Expired(now, s_net.deadline) && HelloAccepted(frame->payload, frame->payload_length)) {
    s_net.state = NET_ONLINE;
    s_net.last_pong = now;
    s_net.deadline = now + PING_INTERVAL_MS;
  } else if (s_net.state == NET_ONLINE && frame->type == NET_PROTO_PONG &&
             frame->payload_length == 0U && s_net.ping_pending &&
             frame->seq == s_net.ping_seq && frame->tick_ms == s_net.ping_tick &&
             now - s_net.last_pong < PONG_TIMEOUT_MS) {
    s_net.ping_pending = false;
    s_net.rtt_ms = now - s_net.ping_tick;
    s_net.last_pong = now;
  }
}

static void ReceiveTcp(const uint8_t *bytes, size_t length)
{
  NetProto_Feed(&s_net.parser, bytes, length, ReceiveFrame, NULL);
}

static void EscapeJson(char *out, const char *text, size_t capacity)
{
  static const char hex[] = "0123456789abcdef";
  for (size_t i = 0U; i < capacity && text[i] != '\0'; ++i) {
    const unsigned char ch = (unsigned char)text[i];
    if (ch < ' ') {
      memcpy(out, "\\u00", 4U);
      out += 4;
      *out++ = hex[ch >> 4];
      *out++ = hex[ch & 0x0FU];
    } else {
      if (ch == '"' || ch == '\\') {
        *out++ = '\\';
      }
      *out++ = (char)ch;
    }
  }
  *out = '\0';
}

static bool SendFrame(NetProto_Type type, const uint8_t *payload, uint16_t length, uint32_t now)
{
  uint8_t bytes[DRV_L610_TCP_MAX_SEND];
  const NetProto_Frame frame = {
    .type = type,
    .flags = 0U,
    .seq = s_net.next_seq,
    .tick_ms = now,
    .payload = payload,
    .payload_length = length,
  };
  const size_t size = NetProto_Encode(bytes, sizeof(bytes), &frame);
  if (size == 0U || !Drv_L610_TcpSend(bytes, size)) {
    return false;
  }
  ++s_net.next_seq;
  return true;
}

static bool SendHello(const app_config_t *config, const App_Provision *provision, uint32_t now)
{
  char id[6U * 16U + 1U];
  char token[6U * 36U + 1U];
  char payload[DRV_L610_TCP_MAX_SEND - NET_PROTO_OVERHEAD + 1U];
  EscapeJson(id, provision->gateway_device_id, 16U);
  EscapeJson(token, provision->gateway_token, 36U);
  const int length = snprintf(payload, sizeof(payload),
                              "{\"id\":\"%s\",\"token\":\"%s\",\"boot_id\":\"%s\",\"net\":\"4g\","
                              "\"fs\":250,\"n\":%u,\"fw\":\"2.0.0\",\"cfg_ver\":%lu,"
                              "\"sdram_pending_blocks\":%lu,\"cap\":[\"4g\"]}",
                              id, token, App_Config_GetBootId(), SDRAM_ECG_SAMPLES_PER_BLOCK,
                              (unsigned long)config->cfg_ver, (unsigned long)Drv_SDRAM_GetPendingCount());
  return length > 0 && (size_t)length < sizeof(payload) &&
         SendFrame(NET_PROTO_HELLO, (const uint8_t *)payload, (uint16_t)length, now);
}

static void PollSession(const app_config_t *config, const App_Provision *provision)
{
  Drv_L610_TcpPoll(ReceiveTcp);
  const uint32_t now = HAL_GetTick();
  switch (s_net.state) {
    case NET_RETRY:
      if (Expired(now, s_net.deadline)) {
        if (Drv_L610_TcpConnect(provision->gateway_host, provision->gateway_port)) {
          s_net.state = NET_CONNECTING;
        } else {
          Retry(now);
        }
      }
      break;
    case NET_CONNECTING:
      if (Drv_L610_TcpCanSend() && SendHello(config, provision, now)) {
        s_net.state = NET_WAIT_HELLO;
        s_net.deadline = now + HELLO_TIMEOUT_MS;
      } else if (!Drv_L610_TcpIsConnecting()) {
        Retry(now);
      }
      break;
    case NET_WAIT_HELLO:
      if (!Drv_L610_TcpIsConnected() || Expired(now, s_net.deadline)) {
        Retry(now);
      }
      break;
    case NET_ONLINE:
      if (!Drv_L610_TcpIsConnected() || now - s_net.last_pong >= PONG_TIMEOUT_MS) {
        Retry(now);
      } else if (Expired(now, s_net.deadline) && !s_net.ping_pending && Drv_L610_TcpCanSend()) {
        s_net.ping_seq = s_net.next_seq;
        s_net.ping_tick = now;
        if (SendFrame(NET_PROTO_PING, NULL, 0U, now)) {
          s_net.ping_pending = true;
          s_net.deadline = now + PING_INTERVAL_MS;
        } else {
          Retry(now);
        }
      }
      break;
    default:
      break;
  }
}

void App_Net_Thread(void *argument)
{
  (void)argument;
  app_config_t config;
  App_Config_GetSnapshot(&config);
  const App_Provision *provision = App_Provision_Get();
  if (provision != NULL && provision->gateway_port != 0U &&
      provision->gateway_host[0] && provision->gateway_device_id[0] && provision->gateway_token[0] &&
      strlen(provision->gateway_device_id) <= 16U && strlen(provision->gateway_token) <= 36U &&
      config.net_policy != NET_POLICY_WIFI_ONLY) {
    s_net.state = NET_RETRY;
    s_net.deadline = HAL_GetTick();
  }
  for (;;) {
    if (s_net.state != NET_DISABLED) {
      PollSession(&config, provision);
    }
    osDelay(s_net.state == NET_DISABLED ? 1000U : 5U);
  }
}
