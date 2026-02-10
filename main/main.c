/*
 * ChaseMeUp Firmware — Main Application
 *
 * ESP32-S3 composite USB device:
 *   1) CDC-ACM serial port — bidirectional binary protocol with Android app
 *   2) UAC2 Microphone    — isochronous audio streaming when host opens mic
 *
 * Architecture:
 *   - TinyUSB Task:       Created internally by tinyusb_driver_install() — runs
 * tud_task()
 *   - CDC Handler Task:   Reads/parses CDC frames, manages protocol state (core
 * 1)
 *   - Status Task:        Sends PLAYHEAD/FLOW messages every ~50ms (core 1)
 *   - Audio Feeder Timer: ESP timer callback, feeds PCM to UAC at 1ms intervals
 *
 *   LED:  Solid = connected, Slow blink = idle, Fast blink = streaming
 */

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tinyusb.h"
#include "tusb.h"
#include <stdio.h>
#include <string.h>

#include "audio_handler.h"
#include "cdc_handler.h"
#include "pcm_buffer.h"
#include "protocol.h"
#include "usb_descriptors.h"

static const char *TAG = "MAIN";

/* ------------------------------------------------------------------ */
/*  LED Configuration                                                  */
/* ------------------------------------------------------------------ */
#define LED_PIN GPIO_NUM_48 /* Onboard LED on most ESP32-S3 devkits */
#define LED_BLINK_SLOW_MS 1000
#define LED_BLINK_FAST_MS 100
#define LED_SOLID (-1)

static volatile int s_led_interval_ms = LED_BLINK_SLOW_MS;

/* ------------------------------------------------------------------ */
/*  TinyUSB Event Callback (replaces tud_mount_cb / tud_umount_cb)     */
/*                                                                     */
/*  esp_tinyusb already defines tud_mount_cb/tud_umount_cb internally, */
/*  so we use the event_cb mechanism to receive USB events.            */
/* ------------------------------------------------------------------ */
static void tinyusb_event_handler(tinyusb_event_t *event, void *arg) {
  (void)arg;
  switch (event->id) {
  case TINYUSB_EVENT_ATTACHED:
    ESP_LOGI(TAG, "USB Device mounted (configured)");
    s_led_interval_ms = LED_BLINK_SLOW_MS; /* connected, idle */
    break;
  case TINYUSB_EVENT_DETACHED:
    ESP_LOGI(TAG, "USB Device unmounted");
    cdc_reset_state();
    audio_handler_init();
    pcm_buf_clear();
    s_led_interval_ms = LED_BLINK_SLOW_MS;
    break;
  default:
    break;
  }
}

/* CDC line state callback (DTR/RTS) — used for connect/disconnect detection */
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) {
  (void)itf;
  ESP_LOGI(TAG, "CDC line state: DTR=%d, RTS=%d", dtr, rts);
  if (!dtr) {
    /* Host closed the serial port — reset protocol state */
    cdc_reset_state();
  }
}

/* CDC receive callback — data available */
void tud_cdc_rx_cb(uint8_t itf) {
  (void)itf;
  /* CDC handler task polls for data, so no action needed here */
}

/* ------------------------------------------------------------------ */
/*  Audio Feeder Timer (1 ms interval via ESP high-res timer)          */
/*                                                                     */
/*  This runs in the ESP timer task context.                           */
/*  We keep it lightweight: just feed PCM → UAC.                       */
/* ------------------------------------------------------------------ */
static void audio_feeder_timer_cb(void *arg) {
  (void)arg;
  audio_handler_feed();
}

/* ------------------------------------------------------------------ */
/*  CDC Handler Task — Parses incoming protocol frames                 */
/* ------------------------------------------------------------------ */
static void cdc_handler_task(void *arg) {
  (void)arg;
  ESP_LOGI(TAG, "CDC handler task started");
  while (1) {
    cdc_handler_process();
    vTaskDelay(pdMS_TO_TICKS(10)); /* 10ms polling — prevents WDT on IDLE1 */
  }
}

/* ------------------------------------------------------------------ */
/*  Status Reporter Task — Sends PLAYHEAD/FLOW at ~20Hz                */
/* ------------------------------------------------------------------ */
static void status_task(void *arg) {
  (void)arg;
  ESP_LOGI(TAG, "Status reporter task started");
  while (1) {
    audio_handler_send_status();
    vTaskDelay(pdMS_TO_TICKS(50)); /* ~20Hz */
  }
}

/* ------------------------------------------------------------------ */
/*  LED Task — Visual status indicator                                 */
/* ------------------------------------------------------------------ */
static void led_task(void *arg) {
  (void)arg;
  bool led_state = false;

  while (1) {
    /* Update blink speed based on stream state */
    if (audio_is_stream_active()) {
      s_led_interval_ms = LED_BLINK_FAST_MS;
    } else if (tud_mounted()) {
      s_led_interval_ms = LED_BLINK_SLOW_MS;
    }

    int interval = s_led_interval_ms;
    if (interval == LED_SOLID) {
      gpio_set_level(LED_PIN, 1);
      vTaskDelay(pdMS_TO_TICKS(100));
    } else {
      led_state = !led_state;
      gpio_set_level(LED_PIN, led_state ? 1 : 0);
      vTaskDelay(pdMS_TO_TICKS(interval / 2));
    }
  }
}

/* ------------------------------------------------------------------ */
/*  Main Entry Point                                                   */
/* ------------------------------------------------------------------ */
void app_main(void) {
  ESP_LOGI(TAG, "========================================");
  ESP_LOGI(TAG, "  ChaseMeUp HIL Audio Interface v1.0");
  ESP_LOGI(TAG, "  Composite USB: CDC-ACM + UAC2 Mic");
  ESP_LOGI(TAG, "========================================");

  /* 3-second safety delay for reflash window */
  ESP_LOGI(TAG, "Safety delay (3s)...");
  vTaskDelay(pdMS_TO_TICKS(3000));

  /* --- GPIO: LED --- */
  gpio_config_t led_conf = {
      .pin_bit_mask = (1ULL << LED_PIN),
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  gpio_config(&led_conf);
  gpio_set_level(LED_PIN, 0);

  /* --- Initialize modules --- */
  pcm_buf_init();
  cdc_handler_init();
  audio_handler_init();

  /* --- Install TinyUSB driver --- */
  ESP_LOGI(TAG, "Installing TinyUSB driver...");
  const tinyusb_config_t tusb_cfg = {
      .task =
          {
              .size = 4096,
              .priority = 5,
              .xCoreID = 0,
          },
      .descriptor =
          {
              .device = &desc_device,
              .qualifier = NULL,
              .string = string_desc_arr,
              .string_count = STRING_DESC_COUNT,
              .full_speed_config = desc_configuration,
              .high_speed_config = NULL,
          },
      .event_cb = tinyusb_event_handler,
      .event_arg = NULL,
  };
  ESP_ERROR_CHECK(tinyusb_driver_install(&tusb_cfg));
  ESP_LOGI(TAG, "TinyUSB driver installed");

  /* --- Create Audio Feeder Timer (1ms high-res timer) --- */
  const esp_timer_create_args_t timer_args = {
      .callback = audio_feeder_timer_cb,
      .arg = NULL,
      .name = "audio_feeder",
      .dispatch_method = ESP_TIMER_TASK,
  };
  esp_timer_handle_t audio_timer;
  ESP_ERROR_CHECK(esp_timer_create(&timer_args, &audio_timer));
  ESP_ERROR_CHECK(
      esp_timer_start_periodic(audio_timer, 1000)); /* 1000 µs = 1 ms */
  ESP_LOGI(TAG, "Audio feeder timer started (1ms interval)");

  /* --- Create FreeRTOS Tasks --- */
  /*
   * Task priorities (higher = more important):
   *   TinyUSB task: Created internally by tinyusb_driver_install (highest)
   *   CDC handler: 3
   *   Status:      2
   *   LED:         1 (lowest)
   */
  xTaskCreatePinnedToCore(cdc_handler_task, "cdc", 4096, NULL, 3, NULL, 1);
  xTaskCreatePinnedToCore(status_task, "status", 2048, NULL, 2, NULL, 1);
  xTaskCreatePinnedToCore(led_task, "led", 2048, NULL, 1, NULL, 1);

  ESP_LOGI(TAG, "All tasks started. Firmware running.");

  /* app_main returns; tasks are running independently */
}