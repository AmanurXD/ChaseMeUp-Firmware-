/*
 * ChaseMeUp Firmware — CDC Data Handler Implementation
 *
 * Reads bytes from CDC, assembles protocol frames, handles each message type,
 * and sends responses back to the Android app.
 */

#include "cdc_handler.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "pcm_buffer.h"
#include "protocol.h"
#include "tusb.h"
#include <string.h>


static const char *TAG = "CDC";

/* ------------------------------------------------------------------ */
/*  State                                                              */
/* ------------------------------------------------------------------ */
static bool s_connected = false; /* HELLO handshake done */
static bool s_prepared = false;  /* LOAD_FILE_META + START_PREPARE received */
static bool s_eos = false;       /* END_OF_STREAM received */
static uint32_t s_total_samples = 0;
static uint16_t s_out_seq = 0; /* outgoing sequence counter */

/* Frame assembly buffer — enough for header + max chunk */
#define ASSEMBLY_BUF_SIZE                                                      \
  (FRAME_HEADER_SIZE + 1024 + 6) /* PCM_CHUNK header + ~500 samples */
static uint8_t
    s_assembly[ASSEMBLY_BUF_SIZE * 2]; /* extra room for partial frames */
static size_t s_assembly_len = 0;

/* CDC write mutex (tud_cdc_write is not thread-safe) */
static SemaphoreHandle_t s_cdc_mutex = NULL;

/* Outgoing frame buffer */
#define TX_BUF_SIZE 256
static uint8_t s_tx_buf[TX_BUF_SIZE];

/* ------------------------------------------------------------------ */
/*  Firmware info                                                      */
/* ------------------------------------------------------------------ */
#define FW_MAJOR 1
#define FW_MINOR 0
#define DEVICE_NAME "ChaseMeUp-S3"
#define MAX_CHUNK_SAMPLES 240 /* ~5ms at 48kHz mono */

/* ------------------------------------------------------------------ */
/*  Init                                                               */
/* ------------------------------------------------------------------ */
void cdc_handler_init(void) {
  s_cdc_mutex = xSemaphoreCreateMutex();
  configASSERT(s_cdc_mutex);
  cdc_reset_state();
}

/* ------------------------------------------------------------------ */
/*  Public state queries                                               */
/* ------------------------------------------------------------------ */
bool cdc_is_connected(void) { return s_connected; }
bool cdc_is_prepared(void) { return s_prepared; }
bool cdc_is_eos(void) { return s_eos; }
uint32_t cdc_get_total_samples(void) { return s_total_samples; }

uint16_t cdc_next_seq(void) { return s_out_seq++; }

void cdc_reset_state(void) {
  s_connected = false;
  s_prepared = false;
  s_eos = false;
  s_total_samples = 0;
  s_assembly_len = 0;
  pcm_buf_clear();
}

/* ------------------------------------------------------------------ */
/*  CDC Send                                                           */
/* ------------------------------------------------------------------ */
bool cdc_send_frame(const uint8_t *frame, size_t len) {
  if (!frame || len == 0)
    return false;
  if (!tud_cdc_connected())
    return false;

  if (xSemaphoreTake(s_cdc_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
    return false;
  }

  uint32_t written = tud_cdc_write(frame, (uint32_t)len);
  tud_cdc_write_flush();

  xSemaphoreGive(s_cdc_mutex);
  return (written == len);
}

/* ------------------------------------------------------------------ */
/*  Message Handlers                                                   */
/* ------------------------------------------------------------------ */

static void handle_hello(const parsed_frame_t *frame) {
  ESP_LOGI(TAG, "HELLO received (seq=%u)", frame->seq);

  /* Parse preferred format from payload (we acknowledge but use our fixed
   * format) */
  /* payload: appNameLen(1) + appName(N) + sampleRate(4) + channels(1) + bits(1)
   */

  s_connected = true;

  /* Send HELLO_ACK */
  size_t flen = build_hello_ack(cdc_next_seq(), DEVICE_NAME, FW_MAJOR, FW_MINOR,
                                MAX_CHUNK_SAMPLES, s_tx_buf, TX_BUF_SIZE);
  if (flen > 0) {
    cdc_send_frame(s_tx_buf, flen);
    ESP_LOGI(TAG, "HELLO_ACK sent");
  }
}

static void handle_set_format(const parsed_frame_t *frame) {
  ESP_LOGI(TAG, "SET_FORMAT received (seq=%u)", frame->seq);
  /* We operate at fixed 48kHz/mono/16bit — acknowledge but don't change */
}

static void handle_load_file_meta(const parsed_frame_t *frame) {
  if (frame->payload_len < sizeof(load_file_meta_payload_t)) {
    ESP_LOGW(TAG, "LOAD_FILE_META too short");
    return;
  }
  const load_file_meta_payload_t *meta =
      (const load_file_meta_payload_t *)frame->payload;
  s_total_samples = meta->total_samples;
  s_eos = false;
  pcm_buf_clear();

  ESP_LOGI(TAG, "LOAD_FILE_META: duration=%lums, totalSamples=%lu",
           (unsigned long)meta->duration_ms,
           (unsigned long)meta->total_samples);
}

static void handle_start_prepare(const parsed_frame_t *frame) {
  ESP_LOGI(TAG, "START_PREPARE received");
  s_prepared = true;
}

static void handle_pcm_chunk(const parsed_frame_t *frame) {
  if (frame->payload_len < sizeof(pcm_chunk_header_t)) {
    return;
  }
  const pcm_chunk_header_t *chunk = (const pcm_chunk_header_t *)frame->payload;
  uint16_t sample_count = chunk->sample_count;
  size_t data_bytes = sample_count * 2; /* 16-bit mono = 2 bytes per sample */

  if (frame->payload_len < sizeof(pcm_chunk_header_t) + data_bytes) {
    ESP_LOGW(TAG, "PCM_CHUNK payload too short");
    return;
  }

  const uint8_t *pcm_data = frame->payload + sizeof(pcm_chunk_header_t);
  size_t written = pcm_buf_write(pcm_data, data_bytes);

  if (written < data_bytes) {
    ESP_LOGW(TAG, "PCM buffer overflow, dropped %u bytes",
             (unsigned)(data_bytes - written));
  }
}

static void handle_end_of_stream(const parsed_frame_t *frame) {
  ESP_LOGI(TAG, "END_OF_STREAM received");
  s_eos = true;
}

static void handle_stop(const parsed_frame_t *frame) {
  ESP_LOGI(TAG, "STOP received");
  s_prepared = false;
  s_eos = false;
  pcm_buf_clear();
}

static void handle_seek(const parsed_frame_t *frame) {
  if (frame->payload_len < sizeof(seek_payload_t)) {
    return;
  }
  const seek_payload_t *seek = (const seek_payload_t *)frame->payload;
  ESP_LOGI(TAG, "SEEK to sample %lu", (unsigned long)seek->target_sample);
  pcm_buf_clear();
  s_eos = false;
  /* The audio handler will pick up the new consumed_samples from SEEK
   * processing */
}

/* ------------------------------------------------------------------ */
/*  Frame Dispatch                                                     */
/* ------------------------------------------------------------------ */
static void dispatch_frame(const parsed_frame_t *frame) {
  switch (frame->msg_type) {
  case MSG_HELLO:
    handle_hello(frame);
    break;
  case MSG_SET_FORMAT:
    handle_set_format(frame);
    break;
  case MSG_LOAD_FILE_META:
    handle_load_file_meta(frame);
    break;
  case MSG_START_PREPARE:
    handle_start_prepare(frame);
    break;
  case MSG_PCM_CHUNK:
    handle_pcm_chunk(frame);
    break;
  case MSG_END_OF_STREAM:
    handle_end_of_stream(frame);
    break;
  case MSG_STOP:
    handle_stop(frame);
    break;
  case MSG_SEEK:
    handle_seek(frame);
    break;
  default:
    ESP_LOGW(TAG, "Unknown msg type 0x%02X", frame->msg_type);
    break;
  }
}

/* ------------------------------------------------------------------ */
/*  Main Process Loop                                                  */
/* ------------------------------------------------------------------ */
void cdc_handler_process(void) {
  if (!tud_cdc_available())
    return;

  /* Read whatever is available from CDC */
  size_t space = sizeof(s_assembly) - s_assembly_len;
  if (space == 0) {
    /* Assembly buffer full without a valid frame — reset */
    ESP_LOGW(TAG, "Assembly buffer overflow, resetting");
    s_assembly_len = 0;
    return;
  }

  uint32_t count = tud_cdc_read(&s_assembly[s_assembly_len], (uint32_t)space);
  s_assembly_len += count;

  /* Try to parse frames from the assembly buffer */
  size_t offset = 0;
  while (offset + FRAME_HEADER_SIZE <= s_assembly_len) {
    /* Scan for magic bytes */
    if (s_assembly[offset] != MAGIC_BYTE_0 ||
        s_assembly[offset + 1] != MAGIC_BYTE_1) {
      offset++;
      continue;
    }

    parsed_frame_t frame;
    if (protocol_parse_frame(&s_assembly[offset], s_assembly_len - offset,
                             &frame)) {
      dispatch_frame(&frame);
      offset += FRAME_HEADER_SIZE + frame.payload_len;
    } else {
      /* Might be incomplete — wait for more data */
      break;
    }
  }

  /* Shift remaining data to beginning of buffer */
  if (offset > 0) {
    size_t remaining = s_assembly_len - offset;
    if (remaining > 0) {
      memmove(s_assembly, &s_assembly[offset], remaining);
    }
    s_assembly_len = remaining;
  }
}
