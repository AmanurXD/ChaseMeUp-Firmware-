/*
 * ChaseMeUp Firmware — Binary Protocol (Header)
 *
 * Frame format (14-byte header):
 *   [0..1]  Magic: 0x48 0x49 ('H' 'I')
 *   [2]     Version: 0x01
 *   [3]     MsgType
 *   [4..5]  Seq (uint16 LE)
 *   [6..9]  PayloadLen (uint32 LE)
 *   [10..13] CRC32 (over header bytes 0-9 + payload)
 *   [14..N] Payload
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


/* ------------------------------------------------------------------ */
/*  Constants                                                          */
/* ------------------------------------------------------------------ */
#define MAGIC_BYTE_0 0x48 /* 'H' */
#define MAGIC_BYTE_1 0x49 /* 'I' */
#define PROTOCOL_VERSION 0x01
#define FRAME_HEADER_SIZE 14

/* Maximum payload we accept (64 KB — larger than any realistic PCM_CHUNK) */
#define MAX_PAYLOAD_SIZE (64 * 1024)

/* ------------------------------------------------------------------ */
/*  Message Types: Android → ESP32 (Incoming)                          */
/* ------------------------------------------------------------------ */
#define MSG_HELLO 0x01
#define MSG_SET_FORMAT 0x02
#define MSG_LOAD_FILE_META 0x03
#define MSG_START_PREPARE 0x04
#define MSG_PCM_CHUNK 0x05
#define MSG_END_OF_STREAM 0x06
#define MSG_STOP 0x07
#define MSG_SEEK 0x08

/* ------------------------------------------------------------------ */
/*  Message Types: ESP32 → Android (Outgoing)                          */
/* ------------------------------------------------------------------ */
#define MSG_HELLO_ACK 0x81
#define MSG_FLOW 0x82
#define MSG_STREAM_STATE 0x83
#define MSG_PLAYHEAD 0x84
#define MSG_ERROR 0x85

/* ------------------------------------------------------------------ */
/*  Stream States & Reasons                                            */
/* ------------------------------------------------------------------ */
#define STREAM_PAUSED 0
#define STREAM_ACTIVE 1

#define REASON_HOST_NOT_POLLING 0
#define REASON_HOST_POLLING 1
#define REASON_APP_STOPPED 2
#define REASON_UNDERRUN 3
#define REASON_FORMAT_CHANGE 4

/* ------------------------------------------------------------------ */
/*  Packed Structures                                                  */
/* ------------------------------------------------------------------ */
#pragma pack(push, 1)

/* 14-byte frame header */
typedef struct {
  uint8_t magic[2];
  uint8_t version;
  uint8_t msg_type;
  uint16_t seq;
  uint32_t payload_len;
  uint32_t crc;
} frame_header_t;

/* --- Incoming payloads --- */

typedef struct {
  uint8_t app_name_len;
  /* followed by: uint8_t app_name[app_name_len] */
  /* followed by: uint32_t sample_rate, uint8_t channels, uint8_t bits */
} hello_payload_header_t;

typedef struct {
  uint32_t sample_rate;
  uint8_t channels;
  uint8_t bits;
} set_format_payload_t;

typedef struct {
  uint32_t duration_ms;
  uint32_t total_samples;
  uint8_t codec; /* 1 = PCM16LE */
  uint8_t reserved;
  uint8_t file_name_len;
  /* followed by: uint8_t file_name[file_name_len] */
} load_file_meta_payload_t;

typedef struct {
  uint32_t start_sample_index;
  uint16_t sample_count;
  /* followed by: uint8_t data[sample_count * channels * (bits/8)] */
} pcm_chunk_header_t;

typedef struct {
  uint32_t target_sample;
} seek_payload_t;

/* --- Outgoing payloads --- */

typedef struct {
  uint8_t device_name_len;
  /* followed by: uint8_t device_name[device_name_len] */
  /* followed by: uint8_t fw_major, uint8_t fw_minor, uint16_t max_chunk_samples
   */
} hello_ack_header_t;

typedef struct {
  uint8_t state;
  uint8_t reason;
} stream_state_payload_t;

typedef struct {
  uint32_t consumed_samples;
  uint32_t queued_samples;
} playhead_payload_t;

typedef struct {
  uint16_t recommended_chunk_samples;
  uint16_t buffer_fill_permille;
} flow_payload_t;

typedef struct {
  uint16_t code;
  uint8_t msg_len;
  /* followed by: uint8_t msg[msg_len] */
} error_payload_header_t;

#pragma pack(pop)

/* ------------------------------------------------------------------ */
/*  Parsed frame (result of protocol_parse_frame)                      */
/* ------------------------------------------------------------------ */
typedef struct {
  uint8_t msg_type;
  uint16_t seq;
  uint32_t payload_len;
  const uint8_t *payload; /* points into the input buffer */
} parsed_frame_t;

/* ------------------------------------------------------------------ */
/*  API                                                                */
/* ------------------------------------------------------------------ */

/* CRC32 (polynomial 0xEDB88320, same as Android app) */
uint32_t crc32_calc(const uint8_t *data, size_t len);

/*
 * Parse a complete frame from `buf` (which must contain at least `len` bytes).
 * Returns true if a valid frame was found at buf[0].
 * On success, `out` is populated. `out->payload` points into `buf`.
 */
bool protocol_parse_frame(const uint8_t *buf, size_t len, parsed_frame_t *out);

/*
 * Build a frame into `out_buf`. Returns total frame size on success, 0 on
 * error. `out_buf` must be at least FRAME_HEADER_SIZE + payload_len bytes.
 * `seq` is the sequence number to stamp on this frame.
 */
size_t protocol_build_frame(uint8_t msg_type, uint16_t seq,
                            const uint8_t *payload, uint32_t payload_len,
                            uint8_t *out_buf, size_t out_buf_size);

/*
 * Convenience builders — return total frame size written to out_buf.
 * Caller manages seq counter.
 */
size_t build_hello_ack(uint16_t seq, const char *device_name, uint8_t fw_major,
                       uint8_t fw_minor, uint16_t max_chunk_samples,
                       uint8_t *out_buf, size_t out_buf_size);

size_t build_stream_state(uint16_t seq, uint8_t state, uint8_t reason,
                          uint8_t *out_buf, size_t out_buf_size);

size_t build_playhead(uint16_t seq, uint32_t consumed_samples,
                      uint32_t queued_samples, uint8_t *out_buf,
                      size_t out_buf_size);

size_t build_flow(uint16_t seq, uint16_t recommended_chunk,
                  uint16_t fill_permille, uint8_t *out_buf,
                  size_t out_buf_size);

size_t build_error(uint16_t seq, uint16_t code, const char *msg,
                   uint8_t *out_buf, size_t out_buf_size);