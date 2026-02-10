/*
 * ChaseMeUp Firmware — CDC Data Handler (Header)
 *
 * Receives binary protocol frames from the Android app over CDC-ACM,
 * parses them, and drives the protocol state machine.
 * Also sends response frames back over CDC.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


/* Initialize the CDC handler (call once at startup) */
void cdc_handler_init(void);

/*
 * Process any pending CDC data. Call this repeatedly from a task.
 * Reads from TinyUSB CDC FIFO, assembles frames, and handles messages.
 */
void cdc_handler_process(void);

/*
 * Send a raw frame over CDC. Thread-safe (uses internal mutex).
 * Returns true on success.
 */
bool cdc_send_frame(const uint8_t *frame, size_t len);

/* Get the current outgoing sequence number and increment it */
uint16_t cdc_next_seq(void);

/* --- Shared state (read by audio handler) --- */

/* Has the app completed the HELLO handshake? */
bool cdc_is_connected(void);

/* Has app sent LOAD_FILE_META + START_PREPARE? (ready to feed audio) */
bool cdc_is_prepared(void);

/* Has app sent END_OF_STREAM? */
bool cdc_is_eos(void);

/* Total samples as reported by LOAD_FILE_META */
uint32_t cdc_get_total_samples(void);

/* Reset all state (on STOP or disconnect) */
void cdc_reset_state(void);
