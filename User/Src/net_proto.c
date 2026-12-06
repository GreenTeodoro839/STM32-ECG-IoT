#include "net_proto.h"

#include <stdbool.h>
#include <string.h>

#define MAGIC_FIRST 0xAAU
#define MAGIC_SECOND 0x55U
#define VERSION 1U

static bool ValidType(NetProto_Type type)
{
  switch (type) {
    case NET_PROTO_HELLO:
    case NET_PROTO_PING:
    case NET_PROTO_CMD_ACK:
    case NET_PROTO_ECG_LIVE:
    case NET_PROTO_ECG_BACKFILL:
    case NET_PROTO_TELEMETRY:
    case NET_PROTO_EVENT:
    case NET_PROTO_HELLO_ACK:
    case NET_PROTO_PONG:
    case NET_PROTO_CMD:
    case NET_PROTO_BACKFILL_ACK:
      return true;
    default:
      return false;
  }
}

static uint16_t Read16(const uint8_t *bytes)
{
  return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
}

static uint32_t Read32(const uint8_t *bytes)
{
  return Read16(bytes) | ((uint32_t)Read16(bytes + 2) << 16);
}

static void Write16(uint8_t *bytes, uint16_t value)
{
  bytes[0] = (uint8_t)value;
  bytes[1] = (uint8_t)(value >> 8);
}

static void Write32(uint8_t *bytes, uint32_t value)
{
  Write16(bytes, (uint16_t)value);
  Write16(bytes + 2, (uint16_t)(value >> 16));
}

static uint16_t FrameCrc(const uint8_t *bytes, size_t length)
{
  uint16_t crc = 0xFFFFU;
  for (size_t i = 0; i < length; ++i) {
    crc ^= (uint16_t)bytes[i] << 8;
    for (unsigned bit = 0; bit < 8U; ++bit) {
      const uint16_t polynomial = (crc & 0x8000U) != 0U ? 0x1021U : 0U;
      crc = (uint16_t)((crc << 1) ^ polynomial);
    }
  }
  return crc;
}

size_t NetProto_Encode(uint8_t *out, size_t capacity, const NetProto_Frame *frame)
{
  const size_t frame_size = NET_PROTO_OVERHEAD + frame->payload_length;
  if (!ValidType(frame->type) || frame->payload_length > NET_PROTO_MAX_PAYLOAD ||
      capacity < frame_size || (frame->payload_length != 0U && frame->payload == NULL)) {
    return 0U;
  }

  out[0] = MAGIC_FIRST;
  out[1] = MAGIC_SECOND;
  out[2] = VERSION;
  out[3] = (uint8_t)frame->type;
  out[4] = frame->flags;
  Write16(out + 5, frame->payload_length);
  Write32(out + 7, frame->seq);
  Write32(out + 11, frame->tick_ms);
  if (frame->payload_length != 0U) {
    memcpy(out + NET_PROTO_HEADER_SIZE, frame->payload, frame->payload_length);
  }
  const size_t crc_offset = frame_size - 2U;
  Write16(out + crc_offset, FrameCrc(out, crc_offset));
  return frame_size;
}

void NetProto_Reset(NetProto_Parser *parser)
{
  parser->length = 0U;
}

static void ParseBuffered(NetProto_Parser *parser, NetProto_OnFrame on_frame, void *context)
{
  size_t consumed = 0U;
  while (consumed < parser->length) {
    const uint8_t *head = parser->bytes + consumed;
    const size_t remaining = parser->length - consumed;
    if (head[0] != MAGIC_FIRST || (remaining >= 2U && head[1] != MAGIC_SECOND)) {
      ++consumed;
      continue;
    }
    if (remaining < NET_PROTO_HEADER_SIZE) {
      break;
    }

    const NetProto_Type type = (NetProto_Type)head[3];
    const uint16_t payload_length = Read16(head + 5);
    if (head[2] != VERSION || !ValidType(type) || payload_length > NET_PROTO_MAX_RX_PAYLOAD) {
      ++consumed;
      continue;
    }
    const size_t frame_size = NET_PROTO_OVERHEAD + payload_length;
    if (remaining < frame_size) {
      break;
    }
    const size_t crc_offset = frame_size - 2U;
    if (Read16(head + crc_offset) != FrameCrc(head, crc_offset)) {
      ++consumed;
      continue;
    }

    const NetProto_Frame frame = {
      .type = type,
      .flags = head[4],
      .seq = Read32(head + 7),
      .tick_ms = Read32(head + 11),
      .payload = head + NET_PROTO_HEADER_SIZE,
      .payload_length = payload_length,
    };
    on_frame(&frame, context);
    consumed += frame_size;
  }

  if (consumed != 0U) {
    parser->length -= consumed;
    memmove(parser->bytes, parser->bytes + consumed, parser->length);
  }
}

void NetProto_Feed(NetProto_Parser *parser, const uint8_t *bytes, size_t length,
                   NetProto_OnFrame on_frame, void *context)
{
  while (length != 0U) {
    const size_t available = sizeof(parser->bytes) - parser->length;
    const size_t count = length < available ? length : available;
    memcpy(parser->bytes + parser->length, bytes, count);
    parser->length += count;
    bytes += count;
    length -= count;
    ParseBuffered(parser, on_frame, context);
  }
}
