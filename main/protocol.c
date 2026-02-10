/*
 * ChaseMeUp Firmware — Binary Protocol Implementation
 *
 * CRC32, frame parsing, frame building, and convenience message builders.
 */

#include "protocol.h"
#include <string.h>

/* ------------------------------------------------------------------ */
/*  CRC32 (polynomial 0xEDB88320, runtime-initialized lookup table)    */
/* ------------------------------------------------------------------ */
static uint32_t crc_table[256];
static bool crc_table_ready = false;

static void crc32_init_table(void) {
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t crc = i;
    for (int j = 0; j < 8; j++) {
      if (crc & 1)
        crc = (crc >> 1) ^ 0xEDB88320;
      else
        crc >>= 1;
    }
    crc_table[i] = crc;
  }
  crc_table_ready = true;
}

uint32_t crc32_calc(const uint8_t *data, size_t len) {
  if (!crc_table_ready) {
    crc32_init_table();
  }

  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < len; i++) {
    crc = (crc >> 8) ^ crc_table[(crc ^ data[i]) & 0xFF];
  }
  return crc ^ 0xFFFFFFFF;
}

/* ------------------------------------------------------------------ */
/*  Frame Parsing                                                      */
/* ------------------------------------------------------------------ */

bool protocol_parse_frame(const uint8_t *buf, size_t len, parsed_frame_t *out) {
  if (!buf || !out || len < FRAME_HEADER_SIZE) {
    return false;
  }

  /* Check magic */
  if (buf[0] != MAGIC_BYTE_0 || buf[1] != MAGIC_BYTE_1) {
    return false;
  }

  /* Check version */
  if (buf[2] != PROTOCOL_VERSION) {
    return false;
  }

  /* Parse header fields (little-endian) */
  uint8_t msg_type = buf[3];
  uint16_t seq = (uint16_t)(buf[4] | (buf[5] << 8));
  uint32_t payload_len =
      (uint32_t)(buf[6] | (buf[7] << 8) | (buf[8] << 16) | (buf[9] << 24));
  uint32_t crc_in =
      (uint32_t)(buf[10] | (buf[11] << 8) | (buf[12] << 16) | (buf[13] << 24));

  /* Sanity check payload length */
  if (payload_len > MAX_PAYLOAD_SIZE) {
    return false;
  }

  /* Check we have enough data */
  size_t total_frame_size = FRAME_HEADER_SIZE + payload_len;
  if (len < total_frame_size) {
    return false;
  }

  /* Verify CRC: computed over header bytes 0-9 (excluding CRC field) + payload
   */
  uint32_t crc_computed = 0xFFFFFFFF;
  if (!crc_table_ready)
    crc32_init_table();

  /* CRC over header bytes 0..9 */
  for (int i = 0; i < 10; i++) {
    crc_computed =
        (crc_computed >> 8) ^ crc_table[(crc_computed ^ buf[i]) & 0xFF];
  }
  /* CRC over payload */
  for (uint32_t i = 0; i < payload_len; i++) {
    crc_computed =
        (crc_computed >> 8) ^
        crc_table[(crc_computed ^ buf[FRAME_HEADER_SIZE + i]) & 0xFF];
  }
  crc_computed ^= 0xFFFFFFFF;

  if (crc_computed != crc_in) {
    return false;
  }

  /* Success */
  out->msg_type = msg_type;
  out->seq = seq;
  out->payload_len = payload_len;
  out->payload = (payload_len > 0) ? &buf[FRAME_HEADER_SIZE] : NULL;

  return true;
}

/* ------------------------------------------------------------------ */
/*  Frame Building                                                     */
/* ------------------------------------------------------------------ */

size_t protocol_build_frame(uint8_t msg_type, uint16_t seq,
                            const uint8_t *payload, uint32_t payload_len,
                            uint8_t *out_buf, size_t out_buf_size) {
  size_t total = FRAME_HEADER_SIZE + payload_len;
  if (out_buf_size < total) {
    return 0;
  }

  /* Header */
  out_buf[0] = MAGIC_BYTE_0;
  out_buf[1] = MAGIC_BYTE_1;
  out_buf[2] = PROTOCOL_VERSION;
  out_buf[3] = msg_type;
  out_buf[4] = (uint8_t)(seq & 0xFF);
  out_buf[5] = (uint8_t)((seq >> 8) & 0xFF);
  out_buf[6] = (uint8_t)(payload_len & 0xFF);
  out_buf[7] = (uint8_t)((payload_len >> 8) & 0xFF);
  out_buf[8] = (uint8_t)((payload_len >> 16) & 0xFF);
  out_buf[9] = (uint8_t)((payload_len >> 24) & 0xFF);

  /* Copy payload */
  if (payload && payload_len > 0) {
    memcpy(&out_buf[FRAME_HEADER_SIZE], payload, payload_len);
  }

  /* Compute CRC over header bytes 0..9 + payload */
  if (!crc_table_ready)
    crc32_init_table();
  uint32_t crc = 0xFFFFFFFF;
  for (int i = 0; i < 10; i++) {
    crc = (crc >> 8) ^ crc_table[(crc ^ out_buf[i]) & 0xFF];
  }
  for (uint32_t i = 0; i < payload_len; i++) {
    crc = (crc >> 8) ^ crc_table[(crc ^ out_buf[FRAME_HEADER_SIZE + i]) & 0xFF];
  }
  crc ^= 0xFFFFFFFF;

  /* Write CRC into header */
  out_buf[10] = (uint8_t)(crc & 0xFF);
  out_buf[11] = (uint8_t)((crc >> 8) & 0xFF);
  out_buf[12] = (uint8_t)((crc >> 16) & 0xFF);
  out_buf[13] = (uint8_t)((crc >> 24) & 0xFF);

  return total;
}

/* ------------------------------------------------------------------ */
/*  Convenience Builders                                               */
/* ------------------------------------------------------------------ */

size_t build_hello_ack(uint16_t seq, const char *device_name, uint8_t fw_major,
                       uint8_t fw_minor, uint16_t max_chunk_samples,
                       uint8_t *out_buf, size_t out_buf_size) {
  uint8_t name_len = (uint8_t)strlen(device_name);
  uint8_t payload[1 + 32 + 1 + 1 + 2]; /* max */
  size_t plen = 0;

  payload[plen++] = name_len;
  memcpy(&payload[plen], device_name, name_len);
  plen += name_len;
  payload[plen++] = fw_major;
  payload[plen++] = fw_minor;
  payload[plen++] = (uint8_t)(max_chunk_samples & 0xFF);
  payload[plen++] = (uint8_t)((max_chunk_samples >> 8) & 0xFF);

  return protocol_build_frame(MSG_HELLO_ACK, seq, payload, (uint32_t)plen,
                              out_buf, out_buf_size);
}

size_t build_stream_state(uint16_t seq, uint8_t state, uint8_t reason,
                          uint8_t *out_buf, size_t out_buf_size) {
  stream_state_payload_t p = {.state = state, .reason = reason};
  return protocol_build_frame(MSG_STREAM_STATE, seq, (const uint8_t *)&p,
                              sizeof(p), out_buf, out_buf_size);
}

size_t build_playhead(uint16_t seq, uint32_t consumed_samples,
                      uint32_t queued_samples, uint8_t *out_buf,
                      size_t out_buf_size) {
  playhead_payload_t p = {.consumed_samples = consumed_samples,
                          .queued_samples = queued_samples};
  return protocol_build_frame(MSG_PLAYHEAD, seq, (const uint8_t *)&p, sizeof(p),
                              out_buf, out_buf_size);
}

size_t build_flow(uint16_t seq, uint16_t recommended_chunk,
                  uint16_t fill_permille, uint8_t *out_buf,
                  size_t out_buf_size) {
  flow_payload_t p = {.recommended_chunk_samples = recommended_chunk,
                      .buffer_fill_permille = fill_permille};
  return protocol_build_frame(MSG_FLOW, seq, (const uint8_t *)&p, sizeof(p),
                              out_buf, out_buf_size);
}

size_t build_error(uint16_t seq, uint16_t code, const char *msg,
                   uint8_t *out_buf, size_t out_buf_size) {
  uint8_t msg_len = msg ? (uint8_t)strlen(msg) : 0;
  if (msg_len > 200)
    msg_len = 200; /* cap */

  uint8_t payload[3 + 200];
  size_t plen = 0;
  payload[plen++] = (uint8_t)(code & 0xFF);
  payload[plen++] = (uint8_t)((code >> 8) & 0xFF);
  payload[plen++] = msg_len;
  if (msg_len > 0) {
    memcpy(&payload[plen], msg, msg_len);
    plen += msg_len;
  }

  return protocol_build_frame(MSG_ERROR, seq, payload, (uint32_t)plen, out_buf,
                              out_buf_size);
}
