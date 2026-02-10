/*
 * ChaseMeUp Firmware — UAC Audio Handler (Header)
 *
 * Manages the UAC2 microphone interface:
 *   - Detects when the USB host opens/closes the audio stream
 *   - Feeds PCM data from the ring buffer into the isochronous endpoint
 *   - Sends STREAM_STATE and PLAYHEAD notifications over CDC
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>


/* Initialize audio handler state */
void audio_handler_init(void);

/*
 * Feed PCM data to the UAC isochronous endpoint.
 * Call this periodically (every ~1ms) from the main loop or a task.
 * Only feeds data when the stream is ACTIVE and PCM buffer has data.
 */
void audio_handler_feed(void);

/*
 * Send periodic status updates (PLAYHEAD, FLOW) over CDC.
 * Call this at a lower rate (~20Hz / every 50ms).
 */
void audio_handler_send_status(void);

/* Is the audio stream currently active? (host is polling isochronous EP) */
bool audio_is_stream_active(void);

/* Get consumed sample count (samples actually sent to UAC endpoint) */
uint32_t audio_get_consumed_samples(void);

/* Reset consumed samples counter (on STOP/SEEK) */
void audio_reset_consumed(void);

/* Set consumed samples to a specific value (on SEEK) */
void audio_set_consumed(uint32_t samples);
