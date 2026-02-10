/*
 * ChaseMeUp Firmware — Composite USB Descriptors
 *
 * Composite device: CDC-ACM (binary protocol data link) + UAC2 Microphone
 *
 * Interface layout:
 *   ITF 0: CDC Communication (EP 0x81 interrupt IN)
 *   ITF 1: CDC Data          (EP 0x02 bulk OUT, EP 0x82 bulk IN)
 *   ITF 2: Audio Control     (no endpoints)
 *   ITF 3: Audio Streaming   (EP 0x83 isochronous IN)
 *
 * NOTE: Descriptor data is passed to tinyusb_driver_install() via config
 * struct. The esp_tinyusb component's descriptors_control.c handles the TinyUSB
 *       callbacks (tud_descriptor_*_cb) — we do NOT define them here.
 */

#include "tusb.h"
#include "tusb_config.h"
#include <string.h>

/* ------------------------------------------------------------------ */
/*  Interface Numbers                                                  */
/* ------------------------------------------------------------------ */
enum {
  ITF_NUM_CDC = 0,
  ITF_NUM_CDC_DATA,
  ITF_NUM_AUDIO_CONTROL,
  ITF_NUM_AUDIO_STREAMING,
  ITF_NUM_TOTAL
};

/* ------------------------------------------------------------------ */
/*  Endpoint Addresses                                                 */
/* ------------------------------------------------------------------ */
#define EPNUM_CDC_NOTIF 0x81 /* CDC notification (interrupt IN) */
#define EPNUM_CDC_OUT 0x02   /* CDC data (bulk OUT) */
#define EPNUM_CDC_IN 0x82    /* CDC data (bulk IN) */
#define EPNUM_AUDIO_IN 0x83  /* Audio mic (isochronous IN) */

/* ------------------------------------------------------------------ */
/*  Configuration Descriptor Total Length                               */
/* ------------------------------------------------------------------ */
#define CONFIG_TOTAL_LEN                                                       \
  (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_AUDIO_MIC_ONE_CH_DESC_LEN)

/* ------------------------------------------------------------------ */
/*  Device Descriptor                                                  */
/* ------------------------------------------------------------------ */
const tusb_desc_device_t desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    /* IAD-capable composite device */
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x303A, /* Espressif VID */
    .idProduct = 0x0102,
    .bcdDevice = 0x0100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

/* ------------------------------------------------------------------ */
/*  Configuration Descriptor                                           */
/* ------------------------------------------------------------------ */
const uint8_t desc_configuration[] = {
    /* Config: 4 interfaces total */
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),

    /* CDC-ACM: interfaces 0+1, for binary protocol data link */
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT,
                       EPNUM_CDC_IN, 64),

    /*
     * UAC2 Microphone (1 channel): interfaces 2+3
     *   - 48 kHz, 16-bit PCM, mono
     *   - Isochronous IN endpoint for mic data
     */
    TUD_AUDIO_MIC_ONE_CH_DESCRIPTOR(
        ITF_NUM_AUDIO_CONTROL, 5, CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX,
        CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX * 8, EPNUM_AUDIO_IN,
        CFG_TUD_AUDIO_EP_SZ_IN),
};

/* ------------------------------------------------------------------ */
/*  String Descriptors                                                 */
/* ------------------------------------------------------------------ */
const char *string_desc_arr[] = {
    (const char[]){0x09, 0x04}, /* 0: English (Language ID) */
    "ChaseMeUp",                /* 1: Manufacturer */
    "ChaseMeUp HIL Audio",      /* 2: Product */
    "123456",                   /* 3: Serial */
    "CDC Port",                 /* 4: CDC Interface */
    "Audio",                    /* 5: Audio Interface */
};