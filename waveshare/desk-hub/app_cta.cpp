#include "app_cta.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <math.h>
#include "esp_heap_caps.h"
#include "lvgl.h"
#include "user_config.h"
#include "secrets.h"
#include "bsp_lvgl_port.h"

#ifndef CTA_PI_HOST
#define CTA_PI_HOST CTA_PI_HOST_DEFAULT
#endif

#ifndef CTA_PI_PORT
#define CTA_PI_PORT CTA_PI_PORT_DEFAULT
#endif

static lv_obj_t *screen_cta = NULL;
static lv_obj_t *label_cta_status = NULL;

static TaskHandle_t ctaTaskHandle = NULL;
static volatile bool ctaRunning = false;
static volatile bool ctaAutoWakePi = false;
static volatile bool ctaForceFullRedraw = true;

// 32x32x3 double buffers (only 6 KB total SRAM!)
static uint8_t curr_rgb[32 * 32 * 3];
static uint8_t prev_rgb[32 * 32 * 3];
static bool prev_valid = false;
static uint8_t last_amoled_bright = 0;
static bool showing_matrix = false;
static uint32_t last_wakeup_sent_ms = 0;

// Inset 32x32 matrix at 13x13 px/cell (416x416 centered with 32px margin on all 4 sides)
// so all four corners clear the Waveshare 2.16" rounded bezel completely.
#define LED_CELL_SIZE   13
#define LED_ORIGIN_XY   32
#define LED_TILE_SIZE   14

// Precomputed 13x13 glowing circular LED mask + 14x14 DMA tile buffer (392 bytes)
static uint8_t led_mask[LED_CELL_SIZE][LED_CELL_SIZE];
static uint8_t gamma_lut[256];
static lv_color_t *tile_buf = NULL;

static void init_led_luts(void) {
  for (int i = 0; i < 256; i++) {
    if (i == 0) {
      gamma_lut[i] = 0;
    } else {
      float g = powf((float)i / 255.0f, 0.80f) * 255.0f;
      int v = (int)(g + 0.5f);
      gamma_lut[i] = (uint8_t)(v > 255 ? 255 : v);
    }
  }

  for (int ly = 0; ly < LED_CELL_SIZE; ly++) {
    for (int lx = 0; lx < LED_CELL_SIZE; lx++) {
      float dx = (float)lx - 6.0f;
      float dy = (float)ly - 6.0f;
      float dist = sqrtf(dx * dx + dy * dy);
      if (dist <= 3.7f) {
        led_mask[ly][lx] = 255;
      } else if (dist < 4.9f) {
        float t = (4.9f - dist) / (4.9f - 3.7f);
        led_mask[ly][lx] = (uint8_t)(t * 255.0f + 0.5f);
      } else {
        // Outer 1px border (0 and 12) is guaranteed 0 so 2-px aligned 14x14 tiles never touch neighbors
        led_mask[ly][lx] = 0;
      }
    }
  }
}

static void set_status_text(const char *msg, uint8_t backlight) {
  if (!screen_cta || !label_cta_status) return;
  if (bsp_lvgl_lock(100)) {
    bsp_lvgl_set_direct_mode(false);
    showing_matrix = false;
    prev_valid = false;
    lv_obj_clear_flag(label_cta_status, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(label_cta_status, msg);
    lv_obj_invalidate(screen_cta);
    if (ctaRunning) {
      Lcd_SetBacklight(backlight);
      last_amoled_bright = backlight;
    }
    bsp_lvgl_unlock();
  }
}

static void send_pi_wakeup(void) {
  uint32_t now = millis();
  if (last_wakeup_sent_ms != 0 && (now - last_wakeup_sent_ms) < 30000UL) {
    return;
  }
  last_wakeup_sent_ms = now;

  WiFiClient wc;
  wc.setTimeout(2500);
  if (wc.connect(CTA_PI_HOST, CTA_PI_PORT)) {
    wc.print(String("GET /wakeup HTTP/1.0\r\nHost: ") + CTA_PI_HOST + "\r\nConnection: close\r\n\r\n");
    uint32_t t0 = millis();
    while (wc.connected() && (millis() - t0) < 1000) {
      while (wc.available()) wc.read();
      vTaskDelay(pdMS_TO_TICKS(10));
    }
    wc.stop();
    Serial.println("CTA: sent /wakeup to Pi");
  }
}

static bool read_exact(WiFiClient &client, uint8_t *dst, size_t n, uint32_t timeout_ms) {
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < n) {
    if (!ctaRunning) return false;
    int avail = client.available();
    if (avail > 0) {
      int r = client.read(dst + got, min((size_t)avail, n - got));
      if (r > 0) {
        got += (size_t)r;
        t0 = millis();
        continue;
      }
    }
    if (!client.connected()) return false;
    if ((millis() - t0) > timeout_ms) return false;
    vTaskDelay(pdMS_TO_TICKS(2));
  }
  return true;
}

static bool skip_http_headers(WiFiClient &client, uint32_t timeout_ms) {
  uint32_t t0 = millis();
  uint8_t state = 0;
  while (ctaRunning && (millis() - t0) < timeout_ms) {
    if (client.available() > 0) {
      int ch = client.read();
      if (ch < 0) continue;
      if (state == 0 && ch == '\r') state = 1;
      else if (state == 1 && ch == '\n') state = 2;
      else if (state == 2 && ch == '\r') state = 3;
      else if (state == 3 && ch == '\n') return true;
      else state = (ch == '\r') ? 1 : 0;
    } else {
      if (!client.connected()) return false;
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
  return false;
}

static void draw_led_cell_locked(int cx, int cy, uint8_t r, uint8_t g, uint8_t b) {
  if (!tile_buf) return;
  const int px0 = LED_ORIGIN_XY + cx * LED_CELL_SIZE;
  const int py0 = LED_ORIGIN_XY + cy * LED_CELL_SIZE;
  const int tx0 = px0 & ~1; // Even-aligned for CO5300/SH8601
  const int ty0 = py0 & ~1;
  const int ox = px0 - tx0; // 0 or 1
  const int oy = py0 - ty0; // 0 or 1

  const lv_color_t black = lv_color_make(0, 0, 0);
  for (int i = 0; i < LED_TILE_SIZE * LED_TILE_SIZE; i++) {
    tile_buf[i] = black;
  }

  if (r || g || b) {
    const uint8_t gr = gamma_lut[r];
    const uint8_t gg = gamma_lut[g];
    const uint8_t gb = gamma_lut[b];
    for (int ly = 0; ly < LED_CELL_SIZE; ly++) {
      const int ty = ly + oy;
      for (int lx = 0; lx < LED_CELL_SIZE; lx++) {
        uint8_t m = led_mask[ly][lx];
        if (m == 0) continue;
        uint8_t pr = (uint8_t)(((uint16_t)gr * m + 127) / 255);
        uint8_t pg = (uint8_t)(((uint16_t)gg * m + 127) / 255);
        uint8_t pb = (uint8_t)(((uint16_t)gb * m + 127) / 255);
        tile_buf[ty * LED_TILE_SIZE + (lx + ox)] = lv_color_make(pr, pg, pb);
      }
    }
  }

  bsp_lcd_draw_bitmap(tx0, ty0, tx0 + LED_TILE_SIZE, ty0 + LED_TILE_SIZE, tile_buf);
}

static void render_frame_to_panel(uint8_t amoled_bright) {
  if (!ctaRunning) return;
  if (!bsp_lvgl_lock(150)) return;

  // Double-check we are still active and on screen_cta
  if (!ctaRunning || lv_scr_act() != screen_cta) {
    bsp_lvgl_unlock();
    return;
  }

  if (!showing_matrix || ctaForceFullRedraw) {
    bsp_lvgl_set_direct_mode(true);
    lv_obj_add_flag(label_cta_status, LV_OBJ_FLAG_HIDDEN);
    bsp_lcd_fill_black();
    showing_matrix = true;
    prev_valid = false;
    ctaForceFullRedraw = false;
  }

  if (amoled_bright != last_amoled_bright) {
    Lcd_SetBacklight(amoled_bright);
    last_amoled_bright = amoled_bright;
  }

  for (int cy = 0; cy < 32; cy++) {
    for (int cx = 0; cx < 32; cx++) {
      const int idx = (cy * 32 + cx) * 3;
      const uint8_t r = curr_rgb[idx];
      const uint8_t g = curr_rgb[idx + 1];
      const uint8_t b = curr_rgb[idx + 2];
      if (!prev_valid) {
        // Screen was just cleared to black; only push lit LEDs on initial frame
        if (r || g || b) {
          draw_led_cell_locked(cx, cy, r, g, b);
        }
      } else if (r != prev_rgb[idx] || g != prev_rgb[idx + 1] || b != prev_rgb[idx + 2]) {
        draw_led_cell_locked(cx, cy, r, g, b);
      }
    }
  }

  memcpy(prev_rgb, curr_rgb, sizeof(curr_rgb));
  prev_valid = true;
  bsp_lvgl_unlock();
}

static void cta_stream_task(void *pvParameters) {
  (void)pvParameters;
  WiFiClient client;

  while (true) {
    if (!ctaRunning) {
      if (client.connected()) {
        client.stop();
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (WiFi.status() != WL_CONNECTED) {
      set_status_text("Waiting for WiFi...", 40);
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }

    if (!client.connected()) {
      set_status_text("Connecting to CTA Pi...", 40);
      client.setTimeout(3000);
      if (!client.connect(CTA_PI_HOST, CTA_PI_PORT)) {
        Serial.printf("CTA: connect to %s:%d failed\n", CTA_PI_HOST, CTA_PI_PORT);
        set_status_text("Pi unreachable\nRetrying...", 40);
        for (int i = 0; i < 20 && ctaRunning; i++) vTaskDelay(pdMS_TO_TICKS(100));
        continue;
      }
      client.setNoDelay(true);
      client.print(String("GET /api/stream.bin?fps=") + CTA_STREAM_FPS +
                   " HTTP/1.0\r\nHost: " + CTA_PI_HOST + "\r\nConnection: close\r\n\r\n");

      if (!skip_http_headers(client, 3000)) {
        Serial.println("CTA: bad HTTP response headers");
        client.stop();
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      Serial.println("CTA: connected to /api/stream.bin");
      ctaForceFullRedraw = true;
    }

    // Read 8-byte binary frame header
    uint8_t hdr[8];
    if (!read_exact(client, hdr, 8, 4000)) {
      if (ctaRunning) Serial.println("CTA: stream read timeout/EOF, reconnecting");
      client.stop();
      continue;
    }

    if (hdr[0] != 'C' || hdr[1] != 'T' || hdr[2] != 1) {
      Serial.println("CTA: header magic/version mismatch, reconnecting");
      client.stop();
      continue;
    }

    const uint8_t flags = hdr[3];
    const uint8_t amoled_bright = hdr[4];
    const uint16_t payload_len = ((uint16_t)hdr[6] << 8) | hdr[7];
    const bool pi_active = (flags & 0x01) != 0;

    if (payload_len > sizeof(curr_rgb)) {
      Serial.printf("CTA: invalid payload_len=%u\n", payload_len);
      client.stop();
      continue;
    }

    if (payload_len > 0) {
      if (!read_exact(client, curr_rgb, payload_len, 4000)) {
        client.stop();
        continue;
      }
    }

    if (!ctaRunning) {
      client.stop();
      continue;
    }

    if (pi_active && payload_len == sizeof(curr_rgb)) {
      render_frame_to_panel(amoled_bright);
    } else {
      // Pi is currently sleeping
      if (ctaAutoWakePi) {
        set_status_text("Waking CTA Pi...", 40);
        send_pi_wakeup();
      } else {
        if (bsp_lvgl_lock(100)) {
          if (ctaRunning) {
            Lcd_SetBacklight(0);
            last_amoled_bright = 0;
            showing_matrix = false;
            prev_valid = false;
          }
          bsp_lvgl_unlock();
        }
      }
    }
  }
}

void app_cta_init(void) {
  init_led_luts();
  tile_buf = (lv_color_t *)heap_caps_malloc(LED_TILE_SIZE * LED_TILE_SIZE * sizeof(lv_color_t), MALLOC_CAP_DMA);
  assert(tile_buf);

  if (bsp_lvgl_lock(0)) {
    screen_cta = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen_cta, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(screen_cta, LV_OPA_COVER, 0);

    label_cta_status = lv_label_create(screen_cta);
    lv_label_set_text(label_cta_status, "CTA Bus Tracker");
    lv_obj_set_style_text_font(label_cta_status, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(label_cta_status, lv_color_hex(0x8899BB), 0);
    lv_obj_set_style_text_align(label_cta_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label_cta_status);
    bsp_lvgl_unlock();
  }

  xTaskCreate(cta_stream_task, "CTA_Stream", 6144, NULL, 3, &ctaTaskHandle);
}

void app_cta_enter(bool auto_wake_pi) {
  ctaAutoWakePi = auto_wake_pi;
  last_wakeup_sent_ms = 0;
  ctaForceFullRedraw = true;
  prev_valid = false;
  showing_matrix = false;
  last_amoled_bright = 0;

  if (bsp_lvgl_lock(0)) {
    bsp_lvgl_set_direct_mode(false);
    lv_obj_clear_flag(label_cta_status, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(label_cta_status, "Connecting to CTA Pi...");
    lv_scr_load(screen_cta);
    lv_obj_invalidate(screen_cta);
    Lcd_SetBacklight(40);
    last_amoled_bright = 40;
    bsp_lvgl_unlock();
  }

  ctaRunning = true;
}

void app_cta_exit(void) {
  ctaRunning = false;
  showing_matrix = false;
  prev_valid = false;
  if (bsp_lvgl_lock(200)) {
    bsp_lvgl_set_direct_mode(false);
    bsp_lvgl_unlock();
  }
}

void app_cta_on_sleep(void) {
  ctaRunning = false;
  showing_matrix = false;
  prev_valid = false;
  if (bsp_lvgl_lock(200)) {
    bsp_lvgl_set_direct_mode(false);
    bsp_lvgl_unlock();
  }
}

void app_cta_on_wake(bool auto_wake_pi) {
  app_cta_enter(auto_wake_pi);
}

void app_cta_loop(bool is_awake) {
  (void)is_awake;
}
