/*
 * ChaseMeUp Firmware - TinyUSB Configuration Override
 *
 * This file overrides the default tusb_config.h from esp_tinyusb component
 * to add Audio Class (UAC2) support alongside CDC-ACM for our composite device.
 *
 * The ESP32-S3 acts as:
 *   1) CDC-ACM serial port  — for binary protocol (data/control link to Android app)
 *   2) UAC2 Microphone      — isochronous IN endpoint, feeds PCM when host polls
 */

#pragma once

#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/*  Include the base ESP-IDF TinyUSB config first                     */
/*  We redefine only what we need to add/override                     */
/* ------------------------------------------------------------------ */

#include "tusb_option.h"

/* ------------------------------------------------------------------ */
/*  General TinyUSB settings (same as esp_tinyusb defaults)           */
/* ------------------------------------------------------------------ */

#define CFG_TUD_ENABLED         1
#define CFG_TUSB_OS             OPT_OS_FREERTOS

#if (CONFIG_IDF_TARGET_ESP32P4)
#define CFG_TUD_MAX_SPEED       OPT_MODE_HIGH_SPEED
#else
#define CFG_TUD_MAX_SPEED       OPT_MODE_FULL_SPEED
#endif

#define CFG_TUD_DWC2_SLAVE_ENABLE   1

#ifndef CFG_TUSB_MEM_SECTION
#   define CFG_TUSB_MEM_SECTION
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#   define CFG_TUSB_MEM_ALIGN       TU_ATTR_ALIGNED(4)
#endif

#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE      64
#endif

/* Debug */
#ifndef CONFIG_TINYUSB_DEBUG_LEVEL
#   define CONFIG_TINYUSB_DEBUG_LEVEL 0
#endif
#define CFG_TUSB_DEBUG              CONFIG_TINYUSB_DEBUG_LEVEL
#define CFG_TUSB_DEBUG_PRINTF       esp_rom_printf

/* ------------------------------------------------------------------ */
/*  Class enables — CDC + Audio                                       */
/* ------------------------------------------------------------------ */

#define CFG_TUD_CDC               1
#define CFG_TUD_AUDIO             1
#define CFG_TUD_MSC               0
#define CFG_TUD_HID               0
#define CFG_TUD_MIDI              0
#define CFG_TUD_VENDOR            0
#define CFG_TUD_ECM_RNDIS         0
#define CFG_TUD_NCM               0
#define CFG_TUD_DFU               0
#define CFG_TUD_DFU_RUNTIME       0
#define CFG_TUD_BTH               0

/* ------------------------------------------------------------------ */
/*  CDC Configuration                                                 */
/* ------------------------------------------------------------------ */

#define CFG_TUD_CDC_RX_BUFSIZE    512
#define CFG_TUD_CDC_TX_BUFSIZE    512
#define CFG_TUD_CDC_EP_BUFSIZE    64

/* ------------------------------------------------------------------ */
/*  Audio Class Configuration (UAC2 Microphone, 1 channel)            */
/*                                                                    */
/*  48 kHz · Mono · 16-bit PCM                                       */
/*  Isochronous IN endpoint, flow control enabled                     */
/* ------------------------------------------------------------------ */

#define CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE              48000

/* 1 channel, 2 bytes per sample (16-bit) */
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX            1
#define CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX    2

/* Descriptor length — one-channel mic macro from TinyUSB */
#define CFG_TUD_AUDIO_FUNC_1_DESC_LEN                 TUD_AUDIO_MIC_ONE_CH_DESC_LEN

/* Control buffer for EP0 class requests */
#define CFG_TUD_AUDIO_FUNC_1_CTRL_BUF_SZ              64

/* Enable IN endpoint (mic = device-to-host) */
#define CFG_TUD_AUDIO_ENABLE_EP_IN                    1

/*
 * EP size calculation:
 *   At 48 kHz, 1ms frame = 48 samples. TUD_AUDIO_EP_SIZE adds +1 for safety.
 *   (48000/1000 + 1) * 2 bytes * 1 channel = 49 * 2 = 98 bytes
 */
#define CFG_TUD_AUDIO_EP_SZ_IN      TUD_AUDIO_EP_SIZE(CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE, \
                                                       CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX, \
                                                       CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX)

/* Max EP size = our only EP size (single rate) */
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX             CFG_TUD_AUDIO_EP_SZ_IN

/* Software FIFO: 4 frames worth of data for buffering */
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ          (4 * CFG_TUD_AUDIO_EP_SZ_IN)

/*
 * Flow control: TinyUSB will pace isochronous IN transfers automatically,
 * sending the correct number of samples per (micro)frame from the FIFO.
 * We just need to keep the FIFO fed via tud_audio_write().
 */
#define CFG_TUD_AUDIO_EP_IN_FLOW_CONTROL              1

#ifdef __cplusplus
}
#endif
