/*
 * ChaseMeUp Firmware — UAC Audio Handler Implementation
 *
 * This is the heart of the firmware — it bridges PCM data from the Android app
 * (received over CDC) to the USB Audio Class microphone interface.
 *
 * KEY MECHANISM:
 * When an app on the USB host opens the microphone, the host sends a
 * SET_INTERFACE request switching the Audio Streaming interface from
 * alternate setting 0 (idle) to alternate setting 1 (streaming).
 * TinyUSB calls tud_audio_set_itf_cb() and tud_audio_set_itf_close_ep_cb()
 * for these transitions. We use these callbacks to detect stream state.
 *
 * When streaming is active:
 *   - We read PCM from the ring buffer and write it via tud_audio_write()
 *   - TinyUSB's flow control paces the isochronous packets at 1ms intervals
 *   - Each 1ms frame carries 48 samples (48kHz) = 96 bytes (mono 16-bit)
 *
 * When streaming is inactive:
 *   - We stop reading PCM (but the app can continue uploading / pre-buffering)
 *   - The consumed_samples counter freezes → progress bar pauses on Android
 */

#include "audio_handler.h"
#include "cdc_handler.h"
#include "esp_log.h"
#include "pcm_buffer.h"
#include "protocol.h"
#include "tusb.h"
#include <string.h>


static const char *TAG = "AUDIO";

/* ------------------------------------------------------------------ */
/*  Audio State                                                        */
/* ------------------------------------------------------------------ */
static volatile bool s_stream_active = false;
static volatile uint32_t s_consumed_samples = 0;
static volatile bool s_state_changed = false; /* flag to send notification */

/* Audio format constants */
#define SAMPLE_RATE 48000
#define BYTES_PER_SAMPLE 2                  /* 16-bit */
#define NUM_CHANNELS 1                      /* mono */
#define SAMPLES_PER_MS (SAMPLE_RATE / 1000) /* 48 */
#define BYTES_PER_MS (SAMPLES_PER_MS * BYTES_PER_SAMPLE * NUM_CHANNELS) /* 96  \
                                                                         */

/* Temp buffer for feeding audio (1ms worth) */
static uint8_t s_feed_buf[BYTES_PER_MS];

/* Silence buffer (zeros) for underrun */
static const uint8_t s_silence[BYTES_PER_MS] = {0};

/* TX buffer for status messages */
static uint8_t s_status_tx_buf[64];

/* ------------------------------------------------------------------ */
/*  UAC2 Control Request Callbacks                                     */
/*  These handle standard audio class requests from the host           */
/* ------------------------------------------------------------------ */

/* Audio controls state */
static bool s_mute[NUM_CHANNELS + 1] = {false};
static uint16_t s_volume[NUM_CHANNELS + 1] = {0};
static uint32_t s_samp_freq = SAMPLE_RATE;
static uint8_t s_clk_valid = 1;

/* Sample frequency range (fixed: only 48kHz) */
static const struct {
  uint16_t wNumSubRanges;
  struct {
    uint32_t bMin;
    uint32_t bMax;
    uint32_t bRes;
  } subrange[1];
} s_sample_freq_rng = {
    .wNumSubRanges = 1,
    .subrange = {{.bMin = SAMPLE_RATE, .bMax = SAMPLE_RATE, .bRes = 0}}};

/* ------------------------------------------------------------------ */
/*  Init                                                               */
/* ------------------------------------------------------------------ */
void audio_handler_init(void) {
  s_stream_active = false;
  s_consumed_samples = 0;
  s_state_changed = false;
}

/* ------------------------------------------------------------------ */
/*  Public Queries                                                     */
/* ------------------------------------------------------------------ */
bool audio_is_stream_active(void) { return s_stream_active; }
uint32_t audio_get_consumed_samples(void) { return s_consumed_samples; }

void audio_reset_consumed(void) { s_consumed_samples = 0; }
void audio_set_consumed(uint32_t s) { s_consumed_samples = s; }

/* ------------------------------------------------------------------ */
/*  Stream Detection Callbacks (called by TinyUSB)                     */
/*                                                                     */
/*  tud_audio_set_itf_cb: host switches to alt setting 1 → ACTIVE      */
/*  tud_audio_set_itf_close_ep_cb: host switches to alt setting 0      */
/* ------------------------------------------------------------------ */

/*
 * Called when the host sets an alternate interface on the audio streaming
 * interface. Alt 0 = idle (no bandwidth), Alt 1 = streaming (isochronous
 * endpoint active).
 */
bool tud_audio_set_itf_cb(uint8_t rhport,
                          tusb_control_request_t const *p_request) {
  (void)rhport;
  uint8_t alt_setting = (uint8_t)p_request->wValue;

  ESP_LOGI(TAG, "SET_INTERFACE alt=%u", alt_setting);

  if (alt_setting == 1) {
    /* Host opened the microphone — stream is now ACTIVE */
    s_stream_active = true;
    s_state_changed = true;
    ESP_LOGI(TAG, ">>> STREAM ACTIVE (Host is polling) <<<");
  }

  return true;
}

/*
 * Called when the host closes the audio endpoint (switches back to alt 0).
 */
bool tud_audio_set_itf_close_ep_cb(uint8_t rhport,
                                   tusb_control_request_t const *p_request) {
  (void)rhport;
  (void)p_request;

  s_stream_active = false;
  s_state_changed = true;
  ESP_LOGI(TAG, ">>> STREAM PAUSED (Host stopped polling) <<<");

  return true;
}

/* ------------------------------------------------------------------ */
/*  Audio Feeding                                                      */
/* ------------------------------------------------------------------ */

void audio_handler_feed(void) {
  if (!s_stream_active)
    return;
  if (!cdc_is_prepared())
    return;

  /* Check if PCM buffer has data */
  size_t avail = pcm_buf_available();

  if (avail >= BYTES_PER_MS) {
    /* Read one millisecond of PCM and feed to UAC */
    size_t read = pcm_buf_read(s_feed_buf, BYTES_PER_MS);
    if (read > 0) {
      tud_audio_write(s_feed_buf, (uint16_t)read);
      s_consumed_samples +=
          (uint32_t)(read / (BYTES_PER_SAMPLE * NUM_CHANNELS));
    }
  } else if (avail > 0) {
    /* Partial data available — feed what we have, pad with silence */
    size_t read = pcm_buf_read(s_feed_buf, avail);
    /* Pad remaining with silence */
    memset(s_feed_buf + read, 0, BYTES_PER_MS - read);
    tud_audio_write(s_feed_buf, BYTES_PER_MS);
    s_consumed_samples += (uint32_t)(read / (BYTES_PER_SAMPLE * NUM_CHANNELS));
  } else {
    /* No data — feed silence to prevent USB underrun */
    tud_audio_write(s_silence, BYTES_PER_MS);
    /* Do NOT increment consumed_samples for silence — progress stays frozen */
  }
}

/* ------------------------------------------------------------------ */
/*  Status Reporting                                                   */
/* ------------------------------------------------------------------ */

void audio_handler_send_status(void) {
  if (!cdc_is_connected())
    return;

  /* Send STREAM_STATE if changed */
  if (s_state_changed) {
    s_state_changed = false;
    uint8_t state = s_stream_active ? STREAM_ACTIVE : STREAM_PAUSED;
    uint8_t reason =
        s_stream_active ? REASON_HOST_POLLING : REASON_HOST_NOT_POLLING;

    size_t flen = build_stream_state(cdc_next_seq(), state, reason,
                                     s_status_tx_buf, sizeof(s_status_tx_buf));
    if (flen > 0) {
      cdc_send_frame(s_status_tx_buf, flen);
    }
  }

  /* Send PLAYHEAD */
  uint32_t consumed = s_consumed_samples;
  uint32_t queued =
      (uint32_t)(pcm_buf_available() / (BYTES_PER_SAMPLE * NUM_CHANNELS));

  size_t flen = build_playhead(cdc_next_seq(), consumed, queued,
                               s_status_tx_buf, sizeof(s_status_tx_buf));
  if (flen > 0) {
    cdc_send_frame(s_status_tx_buf, flen);
  }

  /* Send FLOW */
  uint16_t fill = pcm_buf_fill_permille();
  flen = build_flow(cdc_next_seq(), SAMPLES_PER_MS * 5,
                    fill, /* recommend 5ms chunks */
                    s_status_tx_buf, sizeof(s_status_tx_buf));
  if (flen > 0) {
    cdc_send_frame(s_status_tx_buf, flen);
  }
}

/* ------------------------------------------------------------------ */
/*  UAC2 Audio Class Control Request Callbacks                         */
/*  (Required by TinyUSB for proper UAC2 enumeration)                  */
/* ------------------------------------------------------------------ */

bool tud_audio_set_req_ep_cb(uint8_t rhport,
                             tusb_control_request_t const *p_request,
                             uint8_t *pBuff) {
  (void)rhport;
  (void)pBuff;
  TU_VERIFY(p_request->bRequest == AUDIO_CS_REQ_CUR);
  return false;
}

bool tud_audio_set_req_itf_cb(uint8_t rhport,
                              tusb_control_request_t const *p_request,
                              uint8_t *pBuff) {
  (void)rhport;
  (void)pBuff;
  TU_VERIFY(p_request->bRequest == AUDIO_CS_REQ_CUR);
  return false;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport,
                                 tusb_control_request_t const *p_request,
                                 uint8_t *pBuff) {
  (void)rhport;

  uint8_t channelNum = TU_U16_LOW(p_request->wValue);
  uint8_t ctrlSel = TU_U16_HIGH(p_request->wValue);
  uint8_t entityID = TU_U16_HIGH(p_request->wIndex);

  TU_VERIFY(p_request->bRequest == AUDIO_CS_REQ_CUR);

  /* Feature Unit (ID=2) — mute and volume */
  if (entityID == 2) {
    switch (ctrlSel) {
    case AUDIO_FU_CTRL_MUTE:
      TU_VERIFY(p_request->wLength == sizeof(audio_control_cur_1_t));
      s_mute[channelNum] = ((audio_control_cur_1_t *)pBuff)->bCur;
      return true;

    case AUDIO_FU_CTRL_VOLUME:
      TU_VERIFY(p_request->wLength == sizeof(audio_control_cur_2_t));
      s_volume[channelNum] = (uint16_t)((audio_control_cur_2_t *)pBuff)->bCur;
      return true;

    default:
      return false;
    }
  }
  return false;
}

bool tud_audio_get_req_ep_cb(uint8_t rhport,
                             tusb_control_request_t const *p_request) {
  (void)rhport;
  (void)p_request;
  return false;
}

bool tud_audio_get_req_itf_cb(uint8_t rhport,
                              tusb_control_request_t const *p_request) {
  (void)rhport;
  (void)p_request;
  return false;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport,
                                 tusb_control_request_t const *p_request) {
  (void)rhport;

  uint8_t channelNum = TU_U16_LOW(p_request->wValue);
  uint8_t ctrlSel = TU_U16_HIGH(p_request->wValue);
  uint8_t entityID = TU_U16_HIGH(p_request->wIndex);

  /* Input Terminal (ID=1) — connector control */
  if (entityID == 1) {
    if (ctrlSel == AUDIO_TE_CTRL_CONNECTOR) {
      audio_desc_channel_cluster_t ret;
      ret.bNrChannels = NUM_CHANNELS;
      ret.bmChannelConfig = (audio_channel_config_t)0;
      ret.iChannelNames = 0;
      return tud_audio_buffer_and_schedule_control_xfer(
          rhport, p_request, (void *)&ret, sizeof(ret));
    }
    return false;
  }

  /* Feature Unit (ID=2) — mute and volume */
  if (entityID == 2) {
    switch (ctrlSel) {
    case AUDIO_FU_CTRL_MUTE:
      return tud_control_xfer(rhport, p_request, &s_mute[channelNum], 1);

    case AUDIO_FU_CTRL_VOLUME:
      switch (p_request->bRequest) {
      case AUDIO_CS_REQ_CUR:
        return tud_control_xfer(rhport, p_request, &s_volume[channelNum],
                                sizeof(s_volume[channelNum]));
      case AUDIO_CS_REQ_RANGE: {
        audio_control_range_2_n_t(1) ret;
        ret.wNumSubRanges = 1;
        ret.subrange[0].bMin = -90;
        ret.subrange[0].bMax = 90;
        ret.subrange[0].bRes = 1;
        return tud_audio_buffer_and_schedule_control_xfer(
            rhport, p_request, (void *)&ret, sizeof(ret));
      }
      default:
        return false;
      }
    default:
      return false;
    }
  }

  /* Clock Source (ID=4) — sample frequency */
  if (entityID == 4) {
    switch (ctrlSel) {
    case AUDIO_CS_CTRL_SAM_FREQ:
      switch (p_request->bRequest) {
      case AUDIO_CS_REQ_CUR:
        return tud_audio_buffer_and_schedule_control_xfer(
            rhport, p_request, &s_samp_freq, sizeof(s_samp_freq));
      case AUDIO_CS_REQ_RANGE:
        return tud_control_xfer(rhport, p_request, (void *)&s_sample_freq_rng,
                                sizeof(s_sample_freq_rng));
      default:
        return false;
      }

    case AUDIO_CS_CTRL_CLK_VALID:
      return tud_control_xfer(rhport, p_request, &s_clk_valid,
                              sizeof(s_clk_valid));

    default:
      return false;
    }
  }

  return false;
}
