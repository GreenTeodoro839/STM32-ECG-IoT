#ifndef NET_PROTO_H
#define NET_PROTO_H

#include <stddef.h>
#include <stdint.h>

#define NET_PROTO_HEADER_SIZE 15U
#define NET_PROTO_OVERHEAD (NET_PROTO_HEADER_SIZE + 2U)
#define NET_PROTO_MAX_PAYLOAD 4096U
/* The gateway's v1 downlink messages fit in this device-side receive budget. */
#define NET_PROTO_MAX_RX_PAYLOAD 1024U
#define NET_PROTO_FLAG_WIFI 0x01U

typedef enum {
  NET_PROTO_HELLO = 0x01,
  NET_PROTO_PING = 0x02,
  NET_PROTO_CMD_ACK = 0x03,
  NET_PROTO_ECG_LIVE = 0x10,
  NET_PROTO_ECG_BACKFILL = 0x11,
  NET_PROTO_TELEMETRY = 0x12,
  NET_PROTO_EVENT = 0x13,
  NET_PROTO_HELLO_ACK = 0x81,
  NET_PROTO_PONG = 0x82,
  NET_PROTO_CMD = 0x83,
  NET_PROTO_BACKFILL_ACK = 0x91
} NetProto_Type;

typedef struct {
  NetProto_Type type;
  uint8_t flags;
  uint32_t seq;
  uint32_t tick_ms;
  const uint8_t *payload;
  uint16_t payload_length;
} NetProto_Frame;

typedef struct {
  size_t length;
  uint8_t bytes[NET_PROTO_OVERHEAD + NET_PROTO_MAX_RX_PAYLOAD];
} NetProto_Parser;

typedef void (*NetProto_OnFrame)(const NetProto_Frame *frame, void *context);

/* Returns the encoded length, or zero for an invalid frame or short output. */
size_t NetProto_Encode(uint8_t *out, size_t capacity, const NetProto_Frame *frame);
void NetProto_Reset(NetProto_Parser *parser);
/* The callback borrows the payload until it returns. Feed one TCP stream per parser. */
void NetProto_Feed(NetProto_Parser *parser, const uint8_t *bytes, size_t length,
                   NetProto_OnFrame on_frame, void *context);

#endif
