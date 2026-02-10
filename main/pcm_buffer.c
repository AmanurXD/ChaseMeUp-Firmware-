/*
 * ChaseMeUp Firmware — PCM Ring Buffer Implementation
 *
 * Simple lock-free single-producer single-consumer ring buffer.
 * Producer: CDC handler task (writes PCM_CHUNK data)
 * Consumer: Audio feeder (reads for tud_audio_write)
 *
 * Thread safety: atomic read of head/tail indices is safe on ESP32 (32-bit
 * aligned). We use volatile + compiler barriers. For multi-core safety we use a
 * portMUX spinlock.
 */

#include "pcm_buffer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include <string.h>

static uint8_t pcm_ring[PCM_BUFFER_SIZE];
static volatile size_t write_idx = 0;
static volatile size_t read_idx = 0;
static portMUX_TYPE pcm_spinlock = portMUX_INITIALIZER_UNLOCKED;

void pcm_buf_init(void) {
  portENTER_CRITICAL(&pcm_spinlock);
  write_idx = 0;
  read_idx = 0;
  memset(pcm_ring, 0, PCM_BUFFER_SIZE);
  portEXIT_CRITICAL(&pcm_spinlock);
}

size_t pcm_buf_available(void) {
  size_t w = write_idx;
  size_t r = read_idx;
  return (w - r) & PCM_BUFFER_MASK;
}

size_t pcm_buf_free(void) {
  /* Reserve 1 byte to distinguish full from empty */
  return PCM_BUFFER_SIZE - 1 - pcm_buf_available();
}

size_t pcm_buf_write(const uint8_t *data, size_t len) {
  size_t free_space = pcm_buf_free();
  if (len > free_space) {
    len = free_space; /* Write as much as we can */
  }
  if (len == 0)
    return 0;

  portENTER_CRITICAL(&pcm_spinlock);
  size_t w = write_idx;

  /* Copy in up to two chunks (wrap-around) */
  size_t first_chunk = PCM_BUFFER_SIZE - (w & PCM_BUFFER_MASK);
  if (first_chunk > len)
    first_chunk = len;

  memcpy(&pcm_ring[w & PCM_BUFFER_MASK], data, first_chunk);
  if (len > first_chunk) {
    memcpy(&pcm_ring[0], data + first_chunk, len - first_chunk);
  }

  write_idx = (w + len) & PCM_BUFFER_MASK;
  portEXIT_CRITICAL(&pcm_spinlock);

  return len;
}

size_t pcm_buf_read(uint8_t *data, size_t len) {
  size_t avail = pcm_buf_available();
  if (len > avail) {
    len = avail;
  }
  if (len == 0)
    return 0;

  portENTER_CRITICAL(&pcm_spinlock);
  size_t r = read_idx;

  /* Copy out in up to two chunks (wrap-around) */
  size_t first_chunk = PCM_BUFFER_SIZE - (r & PCM_BUFFER_MASK);
  if (first_chunk > len)
    first_chunk = len;

  memcpy(data, &pcm_ring[r & PCM_BUFFER_MASK], first_chunk);
  if (len > first_chunk) {
    memcpy(data + first_chunk, &pcm_ring[0], len - first_chunk);
  }

  read_idx = (r + len) & PCM_BUFFER_MASK;
  portEXIT_CRITICAL(&pcm_spinlock);

  return len;
}

uint16_t pcm_buf_fill_permille(void) {
  size_t avail = pcm_buf_available();
  return (uint16_t)((avail * 1000) / (PCM_BUFFER_SIZE - 1));
}

void pcm_buf_clear(void) {
  portENTER_CRITICAL(&pcm_spinlock);
  write_idx = 0;
  read_idx = 0;
  portEXIT_CRITICAL(&pcm_spinlock);
}
