#include "app_plant.h"
#include <Arduino.h>
#include <Preferences.h>
#include <time.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <vector>
#include "lvgl.h"
#include "bsp_lvgl_port.h"

#define PLANT_BG_SCAN_INTERVAL_MS (15UL * 60UL * 1000UL)

LV_IMG_DECLARE(happy);
LV_IMG_DECLARE(sad);

static Preferences plantPrefs;
static String targetMac = "";
static std::vector<String> foundSensors;

static volatile bool dataUpdated = false;
static volatile int currentMoisture = -1;
static volatile float currentTempF = -1000.0f;
static volatile bool isSetupMode = false;
static volatile bool plantActive = false;
static volatile bool plantAsleep = false;
static volatile bool bleRadioPaused = false;

static lv_obj_t *screen_setup = NULL;
static lv_obj_t *roller_sensors = NULL;
static lv_obj_t *btn_scan = NULL;
static lv_obj_t *btn_save = NULL;

static lv_obj_t *screen_monitor = NULL;
static lv_obj_t *img_icon = NULL;
static lv_obj_t *label_status = NULL;
static lv_obj_t *label_moist = NULL;
static lv_obj_t *label_time = NULL;

static TaskHandle_t bleTaskHandle = NULL;
static BLEScan *pBLEScan = NULL;
static uint32_t last_ble_scan_time = 0;

class FloraScanCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice advertisedDevice) override {
    String mac = String(advertisedDevice.getAddress().toString().c_str());
    mac.toLowerCase();

    uint8_t *payload = advertisedDevice.getPayload();
    size_t payloadLength = advertisedDevice.getPayloadLength();
    size_t offset = 0;
    bool isFlora = false;

    while (offset < payloadLength) {
      uint8_t length = payload[offset];
      if (length == 0) break;

      uint8_t type = payload[offset + 1];
      if (type == 0x16) { // Service Data
        uint16_t uuid = payload[offset + 2] | (payload[offset + 3] << 8);
        if (uuid == 0xFE95) {
          isFlora = true;
          if (!isSetupMode && mac == targetMac) {
            if (length >= 5) {
              int dataOffset = offset + 4;
              int frameOffset = dataOffset + 5;
              if (payload[dataOffset] & 0x10) frameOffset += 6;
              if (payload[dataOffset] & 0x20) frameOffset += 1;

              if ((payload[dataOffset] & 0x40) != 0) {
                if (offset + length >= (size_t)(frameOffset + 3)) {
                  uint16_t eventID = payload[frameOffset] | (payload[frameOffset + 1] << 8);
                  uint8_t dataLength = payload[frameOffset + 2];
                  int valOffset = frameOffset + 3;

                  if (eventID == 0x1004 && dataLength == 2) {
                    float c = (payload[valOffset] | (payload[valOffset + 1] << 8)) / 10.0f;
                    currentTempF = (c * 9.0f / 5.0f) + 32.0f;
                    dataUpdated = true;
                  } else if (eventID == 0x1008 && dataLength == 1) {
                    currentMoisture = payload[valOffset];
                    dataUpdated = true;
                  } else if (eventID == 0x100D && dataLength == 3) {
                    float c = (payload[valOffset] | (payload[valOffset + 1] << 8)) / 10.0f;
                    currentTempF = (c * 9.0f / 5.0f) + 32.0f;
                    currentMoisture = payload[valOffset + 2];
                    dataUpdated = true;
                  }
                }
              }
            }
          }
          break;
        }
      }
      offset += length + 1;
    }

    if (isSetupMode && isFlora) {
      bool exists = false;
      for (const String &s : foundSensors) {
        if (s == mac) { exists = true; break; }
      }
      if (!exists) {
        foundSensors.push_back(mac);
        Serial.println("Found Flora: " + mac);
      }
    }
  }
};

static void ble_scan_task(void *pvParameters) {
  BLEDevice::init("");
  pBLEScan = BLEDevice::getScan();
  pBLEScan->setAdvertisedDeviceCallbacks(new FloraScanCallbacks(), true);
  pBLEScan->setActiveScan(true);
  pBLEScan->setInterval(100);
  pBLEScan->setWindow(99);

  while (true) {
    // Pause BLE completely while CTA is actively streaming over shared 2.4 GHz Wi-Fi radio
    if (bleRadioPaused) {
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }

    if (isSetupMode) {
      pBLEScan->start(4, false);
      pBLEScan->clearResults();

      if (bsp_lvgl_lock(0)) {
        if (!foundSensors.empty()) {
          String opts = "";
          for (size_t i = 0; i < foundSensors.size(); i++) {
            opts += foundSensors[i];
            if (i + 1 < foundSensors.size()) opts += "\n";
          }
          lv_roller_set_options(roller_sensors, opts.c_str(), LV_ROLLER_MODE_NORMAL);
        } else {
          lv_roller_set_options(roller_sensors, "Scanning...", LV_ROLLER_MODE_NORMAL);
        }
        bsp_lvgl_unlock();
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
    } else if (plantActive && !plantAsleep) {
      // Active Plant Monitor screen: quick 3s burst scan
      pBLEScan->start(3, false);
      pBLEScan->clearResults();
      last_ble_scan_time = millis();
      vTaskDelay(pdMS_TO_TICKS(1000));
    } else {
      // Screen asleep (or inactive background): silent refresh every 15 minutes
      if (millis() - last_ble_scan_time >= PLANT_BG_SCAN_INTERVAL_MS) {
        pBLEScan->start(3, false);
        pBLEScan->clearResults();
        last_ble_scan_time = millis();
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }
}

static void btn_scan_cb(lv_event_t *e) {
  (void)e;
  foundSensors.clear();
  lv_roller_set_options(roller_sensors, "Scanning...", LV_ROLLER_MODE_NORMAL);
}

static void btn_save_cb(lv_event_t *e) {
  (void)e;
  if (foundSensors.empty()) return;
  uint16_t idx = lv_roller_get_selected(roller_sensors);
  if (idx < foundSensors.size()) {
    String selMac = foundSensors[idx];
    plantPrefs.begin("plant", false);
    plantPrefs.putString("target_mac", selMac);
    plantPrefs.end();
    Serial.println("Saved Flora MAC: " + selMac);
    delay(300);
    esp_restart();
  }
}

static void build_setup_ui(void) {
  screen_setup = lv_obj_create(NULL);

  lv_obj_t *header = lv_label_create(screen_setup);
  lv_label_set_text(header, "Select Flora Sensor");
  lv_obj_set_style_text_font(header, &lv_font_montserrat_32, 0);
  lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 40);

  roller_sensors = lv_roller_create(screen_setup);
  lv_roller_set_options(roller_sensors, "Scanning...", LV_ROLLER_MODE_NORMAL);
  lv_roller_set_visible_row_count(roller_sensors, 4);
  lv_obj_set_width(roller_sensors, 300);
  lv_obj_set_style_text_font(roller_sensors, &lv_font_montserrat_24, 0);
  lv_obj_align(roller_sensors, LV_ALIGN_CENTER, 0, -20);

  btn_scan = lv_btn_create(screen_setup);
  lv_obj_align(btn_scan, LV_ALIGN_BOTTOM_LEFT, 40, -40);
  lv_obj_set_size(btn_scan, 160, 60);
  lv_obj_add_event_cb(btn_scan, btn_scan_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *l_scan = lv_label_create(btn_scan);
  lv_label_set_text(l_scan, "Rescan");
  lv_obj_set_style_text_font(l_scan, &lv_font_montserrat_24, 0);
  lv_obj_center(l_scan);

  btn_save = lv_btn_create(screen_setup);
  lv_obj_align(btn_save, LV_ALIGN_BOTTOM_RIGHT, -40, -40);
  lv_obj_set_size(btn_save, 160, 60);
  lv_obj_add_event_cb(btn_save, btn_save_cb, LV_EVENT_CLICKED, NULL);
  lv_obj_t *l_save = lv_label_create(btn_save);
  lv_label_set_text(l_save, "Save");
  lv_obj_set_style_text_font(l_save, &lv_font_montserrat_24, 0);
  lv_obj_center(l_save);
}

static void build_monitor_ui(void) {
  screen_monitor = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(screen_monitor, lv_color_hex(0x1a1a1a), 0);

  label_time = lv_label_create(screen_monitor);
  lv_label_set_text(label_time, "--:--");
  lv_obj_set_style_text_font(label_time, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(label_time, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(label_time, LV_ALIGN_TOP_MID, 0, 20);

  img_icon = lv_img_create(screen_monitor);
  lv_img_set_src(img_icon, &happy);
  lv_obj_align(img_icon, LV_ALIGN_CENTER, 0, -50);

  label_status = lv_label_create(screen_monitor);
  lv_obj_set_style_text_font(label_status, &lv_font_montserrat_32, 0);
  lv_obj_set_style_text_align(label_status, LV_TEXT_ALIGN_CENTER, 0);
  String initMsg = "MAC: " + targetMac + "\nWaiting for data...";
  lv_label_set_text(label_status, initMsg.c_str());
  lv_obj_set_style_text_color(label_status, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(label_status, LV_ALIGN_CENTER, 0, 85);

  label_moist = lv_label_create(screen_monitor);
  lv_obj_set_style_text_font(label_moist, &lv_font_montserrat_32, 0);
  lv_label_set_text(label_moist, "Moisture: --%");
  lv_obj_set_style_text_color(label_moist, lv_color_hex(0x88CCFF), 0);
  lv_obj_align(label_moist, LV_ALIGN_CENTER, 0, 140);
}

static void refresh_monitor_labels_locked(void) {
  if (!screen_monitor || isSetupMode) return;
  if (currentMoisture >= 0) {
    lv_label_set_text_fmt(label_moist, "Moisture: %d%%", (int)currentMoisture);
    if (currentMoisture < 15) {
      lv_img_set_src(img_icon, &sad);
      lv_label_set_text(label_status, "WATER ME!");
      lv_obj_set_style_text_color(label_status, lv_color_hex(0xFF4444), 0);
    } else {
      lv_img_set_src(img_icon, &happy);
      lv_label_set_text(label_status, "ALL GOOD");
      lv_obj_set_style_text_color(label_status, lv_color_hex(0x44FF44), 0);
    }
  } else {
    lv_label_set_text(label_status, "Fetching data...");
    lv_obj_set_style_text_color(label_status, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(label_moist, "Moisture: --%");
  }
}

void app_plant_init(void) {
  plantPrefs.begin("plant", true);
  targetMac = plantPrefs.getString("target_mac", "");
  plantPrefs.end();

  isSetupMode = (targetMac == "");

  if (bsp_lvgl_lock(0)) {
    bsp_lvgl_set_direct_mode(false);
    if (isSetupMode) {
      build_setup_ui();
    } else {
      build_monitor_ui();
    }
    bsp_lvgl_unlock();
  }

  xTaskCreate(ble_scan_task, "BLE_Scan", 8192, NULL, 5, &bleTaskHandle);
}

void app_plant_enter(void) {
  plantActive = true;
  plantAsleep = false;
  bleRadioPaused = false;

  if (bsp_lvgl_lock(0)) {
    bsp_lvgl_set_direct_mode(false);
    if (isSetupMode) {
      lv_scr_load(screen_setup);
    } else {
      refresh_monitor_labels_locked();
      lv_scr_load(screen_monitor);
      lv_obj_invalidate(screen_monitor);
    }
    Lcd_SetBacklight(100);
    bsp_lvgl_unlock();
  }
}

void app_plant_exit(void) {
  plantActive = false;
}

void app_plant_on_sleep(void) {
  plantAsleep = true;
}

void app_plant_on_wake(void) {
  plantAsleep = false;
  if (!isSetupMode && plantActive) {
    if (bsp_lvgl_lock(0)) {
      if (currentMoisture < 0) {
        refresh_monitor_labels_locked();
      }
      Lcd_SetBacklight(100);
      lv_obj_invalidate(screen_monitor);
      bsp_lvgl_unlock();
    }
  }
}

void app_plant_set_radio_paused(bool paused) {
  bleRadioPaused = paused;
}

bool app_plant_is_setup_mode(void) {
  return isSetupMode;
}

void app_plant_loop(bool is_awake) {
  if (!plantActive || isSetupMode || !is_awake) return;

  if (dataUpdated) {
    dataUpdated = false;
    if (bsp_lvgl_lock(0)) {
      refresh_monitor_labels_locked();
      bsp_lvgl_unlock();
    }
  }

  struct tm tminfo;
  if (getLocalTime(&tminfo, 0)) {
    char timebuf[16];
    strftime(timebuf, sizeof(timebuf), "%I:%M %p", &tminfo);
    if (bsp_lvgl_lock(0)) {
      lv_label_set_text(label_time, timebuf);
      bsp_lvgl_unlock();
    }
  }
}
