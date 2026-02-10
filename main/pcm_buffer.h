/*
 * ChaseMeUp Firmware — PCM Ring Buffer (Header)
 *
 * Thread-safe ring buffer for PCM sample data.
 * Written by CDC handler (PCM_CHUNK), read by audio feeder (tud_audio_write).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


/*
 * Buffer size: 32768 bytes = ~341 ms at 48kHz/16bit/mono
 * Must be a power of 2 for efficient modulo via bitmask.
 */
#define PCM_BUFFER_SIZE 32768
#define PCM_BUFFER_MASK (PCM_BUFFER_SIZE - 1)

/* Initialize the buffer (call once at startup) */
void pcm_buf_init(void);

/* Write PCM data into the buffer. Returns number of bytes actually written. */
size_t pcm_buf_write(const uint8_t *data, size_t len);

/* Read PCM data from the buffer. Returns number of bytes actually read. */
size_t pcm_buf_read(uint8_t *data, size_t len);

/* Get number of bytes available to read */
size_t pcm_buf_available(void);

/* Get free space in bytes */
size_t pcm_buf_free(void);

/* Get buffer fill level as permille (0–1000) */
uint16_t pcm_buf_fill_permille(void);

/* Clear the buffer (reset read/write pointers) */
void pcm_buf_clear(void);
