/*
 * ChaseMeUp Firmware — USB Descriptors Header
 *
 * Extern declarations for composite USB descriptor data (CDC + UAC2 Mic).
 * The actual data is defined in usb_descriptors.c and passed to
 * tinyusb_driver_install() via the tinyusb_config_t descriptor fields.
 */

#pragma once

#include "tusb.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Device descriptor (composite IAD device) */
extern const tusb_desc_device_t desc_device;

/* Full-speed configuration descriptor (CDC + UAC2 Mic) */
extern const uint8_t desc_configuration[];

/* String descriptors array */
extern const char *string_desc_arr[];

/* Number of string descriptors */
#define STRING_DESC_COUNT 6

#ifdef __cplusplus
}
#endif
