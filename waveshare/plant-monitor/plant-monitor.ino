#include <Arduino.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include "lvgl.h"
#include "user_config.h"
#include "bsp_lvgl_port.h"
#include "./src/port_bsp/i2c_bsp.h"
#include "./src/port_bsp/axp2101_bsp.h"
#include <vector>

// ---------------------------------------------------------
// GLOBALS & DEFINES
// ---------------------------------------------------------
I2cMasterBus I2cMasterBus_(GPIO_NUM_7, GPIO_NUM_8, I2C_NUM_0);
Preferences preferences;

String targetMac = "";
std::vector<String> foundSensors;

bool dataUpdated = false;
int currentMoisture = -1;
float currentTempF = -1000.0;

bool isSetupMode = false;
uint32_t last_touch_time = 0;
bool isScreenOff = false;

// UI Pointers
lv_obj_t * screen_setup;
lv_obj_t * roller_sensors;
lv_obj_t * btn_scan;
lv_obj_t * btn_save;

lv_obj_t * screen_monitor;
lv_obj_t * img_icon;
lv_obj_t * label_status;
lv_obj_t * label_moist;
lv_obj_t * label_bat;

TaskHandle_t bleTaskHandle = NULL;
BLEScan* pBLEScan = NULL;

LV_IMG_DECLARE(happy);
LV_IMG_DECLARE(sad);

// ---------------------------------------------------------
// BLE SCAN CALLBACKS
// ---------------------------------------------------------
class MyScanCallbacks : public BLEAdvertisedDeviceCallbacks {
    void onResult(BLEAdvertisedDevice advertisedDevice) {
        String mac = String(advertisedDevice.getAddress().toString().c_str());
        mac.toLowerCase();

        uint8_t* payload = advertisedDevice.getPayload();
        size_t payloadLength = advertisedDevice.getPayloadLength();
        size_t offset = 0;
        bool isFlora = false;

        // Parse payload for UUID 0xFE95
        while (offset < payloadLength) {
            uint8_t length = payload[offset];
            if (length == 0) break;
            
            uint8_t type = payload[offset + 1];
            if (type == 0x16) { // Service Data
                uint16_t uuid = payload[offset + 2] | (payload[offset + 3] << 8);
                if (uuid == 0xFE95) {
                    isFlora = true;
                    // If in monitor mode and MAC matches, parse data
                    if (!isSetupMode && mac == targetMac) {
                        if (length >= 5) {
                            int dataOffset = offset + 4;
                            int frameOffset = dataOffset + 5; 
                            if (payload[dataOffset] & 0x10) frameOffset += 6; 
                            if (payload[dataOffset] & 0x20) frameOffset += 1; 
                            
                            if ((payload[dataOffset] & 0x40) != 0) { // Has data
                                if (offset + length >= frameOffset + 3) {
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

        // If in Setup Mode, add to foundSensors if it's a Flora
        if (isSetupMode && isFlora) {
            bool exists = false;
            for (String s : foundSensors) {
                if (s == mac) { exists = true; break; }
            }
            if (!exists) {
                foundSensors.push_back(mac);
                Serial.println("Found Flora: " + mac);
            }
        }
    }
};

// ---------------------------------------------------------
// BLE TASK
// ---------------------------------------------------------
void ble_scan_task(void *pvParameters) {
    BLEDevice::init("");
    pBLEScan = BLEDevice::getScan();
    pBLEScan->setAdvertisedDeviceCallbacks(new MyScanCallbacks(), true);
    pBLEScan->setActiveScan(true);
    pBLEScan->setInterval(100);
    pBLEScan->setWindow(99);

    while (true) {
        if (isSetupMode) {
            pBLEScan->start(4, false);
            pBLEScan->clearResults();
            
            // Update Roller UI
            if (bsp_lvgl_lock(0)) {
                if (foundSensors.size() > 0) {
                    String opts = "";
                    for(int i=0; i<foundSensors.size(); i++) {
                        opts += foundSensors[i];
                        if (i < foundSensors.size() - 1) opts += "\n";
                    }
                    lv_roller_set_options(roller_sensors, opts.c_str(), LV_ROLLER_MODE_NORMAL);
                } else {
                    lv_roller_set_options(roller_sensors, "Scanning...", LV_ROLLER_MODE_NORMAL);
                }
                bsp_lvgl_unlock();
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
        } else {
            if (!isScreenOff) {
                // When screen is awake, scan 3s to quickly get data
                pBLEScan->start(3, false);
                pBLEScan->clearResults();
                vTaskDelay(pdMS_TO_TICKS(1000)); 
            } else {
                // When screen is off, suspend BLE entirely to save maximum battery
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
    }
}

// ---------------------------------------------------------
// UI CALLBACKS
// ---------------------------------------------------------
static void btn_scan_cb(lv_event_t * e) {
    foundSensors.clear();
    lv_roller_set_options(roller_sensors, "Scanning...", LV_ROLLER_MODE_NORMAL);
}

static void btn_save_cb(lv_event_t * e) {
    if (foundSensors.size() == 0) return;
    uint16_t idx = lv_roller_get_selected(roller_sensors);
    if (idx < foundSensors.size()) {
        String selMac = foundSensors[idx];
        preferences.begin("plant", false);
        preferences.putString("target_mac", selMac);
        preferences.end();
        Serial.println("Saved MAC: " + selMac);
        delay(500);
        esp_restart();
    }
}

// ---------------------------------------------------------
// UI BUILDERS
// ---------------------------------------------------------
void build_setup_ui() {
    screen_setup = lv_obj_create(NULL);
    
    lv_obj_t * header = lv_label_create(screen_setup);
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
    lv_obj_t * l_scan = lv_label_create(btn_scan);
    lv_label_set_text(l_scan, "Rescan");
    lv_obj_set_style_text_font(l_scan, &lv_font_montserrat_24, 0);
    lv_obj_center(l_scan);

    btn_save = lv_btn_create(screen_setup);
    lv_obj_align(btn_save, LV_ALIGN_BOTTOM_RIGHT, -40, -40);
    lv_obj_set_size(btn_save, 160, 60);
    lv_obj_add_event_cb(btn_save, btn_save_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t * l_save = lv_label_create(btn_save);
    lv_label_set_text(l_save, "Save");
    lv_obj_set_style_text_font(l_save, &lv_font_montserrat_24, 0);
    lv_obj_center(l_save);

    lv_scr_load(screen_setup);
}

void build_monitor_ui() {
    screen_monitor = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(screen_monitor, lv_color_hex(0x1a1a1a), 0);

    label_bat = lv_label_create(screen_monitor);
    lv_label_set_text(label_bat, LV_SYMBOL_BATTERY_FULL " --%");
    lv_obj_set_style_text_font(label_bat, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(label_bat, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(label_bat, LV_ALIGN_TOP_RIGHT, -20, 20);

    img_icon = lv_img_create(screen_monitor);
    lv_img_set_src(img_icon, &happy); // Default placeholder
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

    lv_scr_load(screen_monitor);
}

// ---------------------------------------------------------
// MAIN SETUP & LOOP
// ---------------------------------------------------------
void setup() {
    Serial.begin(115200);
    delay(2000); // Give time for USB CDC to connect
    Serial.println("Plant Monitor Boot");

    // Initialize PMIC and Display
    Custom_PmicPortInit(&I2cMasterBus_, 0x34);
    bsp_lvgl_init(I2cMasterBus_);

    // Read Preferences
    preferences.begin("plant", true);
    targetMac = preferences.getString("target_mac", "");
    preferences.end();
    
    // Determine Mode
    isSetupMode = (targetMac == "");
    
    if (bsp_lvgl_lock(0)) {
        if (isSetupMode) {
            build_setup_ui();
        } else {
            build_monitor_ui();
        }
        bsp_lvgl_unlock();
    }

    // Start BLE Task
    xTaskCreate(ble_scan_task, "BLE_Scan", 8192, NULL, 5, &bleTaskHandle);
    last_touch_time = lv_disp_get_inactive_time(NULL);
}

void loop() {
    // UI Update Loop (Monitor Mode)
    if (!isSetupMode) {
        if (dataUpdated) {
            dataUpdated = false;
            if (bsp_lvgl_lock(0)) {
                // Update Moisture
                if (currentMoisture >= 0) {
                    lv_label_set_text_fmt(label_moist, "Moisture: %d%%", currentMoisture);
                    if (currentMoisture < 15) {
                        lv_img_set_src(img_icon, &sad);
                        lv_label_set_text(label_status, "WATER ME!");
                        lv_obj_set_style_text_color(label_status, lv_color_hex(0xFF4444), 0);
                    } else {
                        lv_img_set_src(img_icon, &happy);
                        lv_label_set_text(label_status, "ALL GOOD");
                        lv_obj_set_style_text_color(label_status, lv_color_hex(0x44FF44), 0);
                    }
                }
                
                // Update Battery
                int bat = Custom_GetBatteryLevel();
                lv_label_set_text_fmt(label_bat, LV_SYMBOL_BATTERY_FULL " %d%%", bat);

                bsp_lvgl_unlock();
            }
        }

        // Sleep Logic
        if (bsp_lvgl_lock(0)) {
            uint32_t inactive = lv_disp_get_inactive_time(NULL);
            
            if (inactive > 30000) { // 30 seconds
                if (!isScreenOff) {
                    Serial.println("Screen OFF (Fake Sleep)");
                    Lcd_SetBacklight(0);
                    isScreenOff = true;
                }
            } else if (inactive < 2000) {
                if (isScreenOff) {
                    Serial.println("Screen ON (Wakeup)");
                    Lcd_SetBacklight(100);
                    isScreenOff = false;
                    
                    // Reset UI to indicate we are fetching fresh data
                    currentMoisture = -1; 
                    lv_label_set_text(label_status, "Fetching data...");
                    lv_obj_set_style_text_color(label_status, lv_color_hex(0xFFFFFF), 0);
                    lv_label_set_text(label_moist, "Moisture: --%");
                }
            }
            bsp_lvgl_unlock();
        }
    }
    
    vTaskDelay(pdMS_TO_TICKS(100)); // Sleep loop
}