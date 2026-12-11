#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <time.h>
#include "lvgl.h"
#include "user_config.h"
#include "secrets.h"
#include "bsp_lvgl_port.h"
#include "./src/port_bsp/i2c_bsp.h"
#include "./src/port_bsp/axp2101_bsp.h"
#include "app_types.h"
#include "app_plant.h"
#include "app_cta.h"

// ---------------------------------------------------------
// GLOBALS
// ---------------------------------------------------------
I2cMasterBus I2cMasterBus_(BSP_I2C_SCL, BSP_I2C_SDA, BSP_I2C_NUM);
Preferences hubPrefs;

static AppId activeApp = APP_PLANT;
static AppId lastManualApp = APP_PLANT;
static bool isScreenOff = false;
static bool inCommuteOverride = false;
static bool wasCommuteHours = false;
static uint32_t lastSleepMs = 0;

// Simple debounced active-low button tracker
struct DebouncedButton {
  int pin;
  bool lastRaw;
  bool stableState;
  uint32_t lastChangeMs;

  void begin(int gpio) {
    pin = gpio;
    pinMode(pin, INPUT_PULLUP);
    bool s = (digitalRead(pin) == LOW);
    lastRaw = s;
    stableState = s;
    lastChangeMs = millis();
  }

  // Returns true once on clean press edge
  bool pollPressed() {
    bool raw = (digitalRead(pin) == LOW);
    uint32_t now = millis();
    if (raw != lastRaw) {
      lastRaw = raw;
      lastChangeMs = now;
    }
    if ((now - lastChangeMs) >= 40 && raw != stableState) {
      stableState = raw;
      if (stableState) return true;
    }
    return false;
  }
};

static DebouncedButton btnBoot;
static DebouncedButton btnKey;

// ---------------------------------------------------------
// HELPERS
// ---------------------------------------------------------
static bool isCommuteHours(void) {
  struct tm tm_now;
  if (!getLocalTime(&tm_now, 0)) return false;
  // Monday (1) through Friday (5), 6:30 AM - 8:30 AM local Chicago time
  if (tm_now.tm_wday < 1 || tm_now.tm_wday > 5) return false;
  int mins = tm_now.tm_hour * 60 + tm_now.tm_min;
  return (mins >= (6 * 60 + 30)) && (mins < (8 * 60 + 30));
}

static void saveLastManualApp(AppId app) {
  lastManualApp = app;
  hubPrefs.begin("deskhub", false);
  hubPrefs.putUChar("last_app", (uint8_t)app);
  hubPrefs.end();
}

static void loadLastManualApp(void) {
  hubPrefs.begin("deskhub", true);
  uint8_t raw = hubPrefs.getUChar("last_app", (uint8_t)APP_PLANT);
  hubPrefs.end();
  lastManualApp = (raw < APP_COUNT) ? (AppId)raw : APP_PLANT;
}

static void triggerActivity(void) {
  if (bsp_lvgl_lock(100)) {
    lv_disp_trig_activity(NULL);
    bsp_lvgl_unlock();
  }
}

static void enterSleep(void) {
  if (isScreenOff) return;
  Serial.println("Hub: entering sleep (screen OFF)");
  isScreenOff = true;
  lastSleepMs = millis();

  if (activeApp == APP_CTA) {
    app_cta_on_sleep();
  } else {
    app_plant_on_sleep();
  }

  // Allow silent background BLE refresh while asleep
  app_plant_set_radio_paused(false);

  if (bsp_lvgl_lock(200)) {
    Lcd_SetBacklight(0);
    bsp_lcd_fill_black();
    bsp_lvgl_unlock();
  }
}

static void switchToApp(AppId target, bool autoWakePi) {
  if (target != activeApp) {
    if (activeApp == APP_CTA) {
      app_cta_exit();
    } else {
      app_plant_exit();
    }
    activeApp = target;
  }

  isScreenOff = false;
  Serial.printf("Hub: active app -> %s (autoWakePi=%d)\n", app_name(activeApp), autoWakePi ? 1 : 0);

  if (activeApp == APP_CTA) {
    app_plant_set_radio_paused(true);
    app_cta_enter(autoWakePi);
  } else {
    app_plant_set_radio_paused(false);
    app_plant_enter();
  }
}

static void wakeIntoApp(AppId target, bool autoWakePi) {
  Serial.printf("Hub: waking into %s\n", app_name(target));
  triggerActivity();
  if (target != activeApp) {
    switchToApp(target, autoWakePi);
    return;
  }

  isScreenOff = false;
  if (activeApp == APP_CTA) {
    app_plant_set_radio_paused(true);
    app_cta_on_wake(autoWakePi);
  } else {
    app_plant_set_radio_paused(false);
    app_plant_on_wake();
  }
}

static void handlePhysicalButtonPress(void) {
  bool commute = isCommuteHours();
  if (isScreenOff) {
    inCommuteOverride = false;
    wakeIntoApp(lastManualApp, /*autoWakePi=*/!commute);
    return;
  }

  // Cycle directly to the next app and remember it across sleep/reboots
  AppId nextApp = (AppId)(((uint8_t)activeApp + 1) % APP_COUNT);
  inCommuteOverride = false;
  saveLastManualApp(nextApp);
  triggerActivity();
  switchToApp(nextApp, /*autoWakePi=*/!commute);
}

// ---------------------------------------------------------
// SETUP & LOOP
// ---------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("Waveshare ESP32-C6 Desk Hub Boot");

  // Physical buttons
  btnBoot.begin(BSP_BTN_BOOT);
  btnKey.begin(BSP_BTN_KEY);

  // PMIC + Display + Touch + LVGL
  Custom_PmicPortInit(&I2cMasterBus_, 0x34);
  bsp_lvgl_init(I2cMasterBus_);

  // Wi-Fi + Chicago CST/CDT NTP
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false); // Keep Wi-Fi latency low for smooth 20 FPS CTA chase animation
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - wifiStart) < 15000UL) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi connected, IP: ");
    Serial.println(WiFi.localIP());
    configTzTime(TZ_CHICAGO, "pool.ntp.org", "time.nist.gov");
    // Wait briefly for initial NTP sync so commute-hour check works on boot
    struct tm tm_boot;
    for (int i = 0; i < 15; i++) {
      if (getLocalTime(&tm_boot, 200)) {
        Serial.printf("NTP synced: %04d-%02d-%02d %02d:%02d\n",
                      tm_boot.tm_year + 1900, tm_boot.tm_mon + 1, tm_boot.tm_mday,
                      tm_boot.tm_hour, tm_boot.tm_min);
        break;
      }
    }
  } else {
    Serial.println("WiFi connect failed - will keep retrying in background");
  }

  // Initialize modular apps
  loadLastManualApp();
  app_plant_init();
  app_cta_init();

  wasCommuteHours = isCommuteHours();

  if (app_plant_is_setup_mode()) {
    // First-boot Mi Flora pairing stays awake
    activeApp = APP_PLANT;
    switchToApp(APP_PLANT, false);
  } else if (wasCommuteHours) {
    // Commute window (6:30-8:30 AM M-F): show CTA Bus Tracker automatically
    inCommuteOverride = true;
    activeApp = APP_CTA;
    switchToApp(APP_CTA, false);
  } else {
    // Outside commute hours: start blank; tapping wakes into lastManualApp (default Plant Monitor)
    activeApp = lastManualApp;
    isScreenOff = false; // Force enterSleep() to run cleanly
    enterSleep();
  }
}

void loop() {
  // 1. Physical button polling (BOOT GPIO 9 or KEY GPIO 10)
  if (btnKey.pollPressed() || btnBoot.pollPressed()) {
    handlePhysicalButtonPress();
  }

  // 2. Commute schedule transitions (6:30-8:30 AM Mon-Fri)
  const bool nowCommute = isCommuteHours();
  if (nowCommute && !wasCommuteHours && !app_plant_is_setup_mode()) {
    // Entered morning commute window -> automatically show CTA Bus Tracker
    Serial.println("Hub: commute window started -> auto CTA");
    inCommuteOverride = true;
    switchToApp(APP_CTA, false);
  } else if (!nowCommute && wasCommuteHours) {
    // Exited morning commute window -> blank display if we were in auto commute mode
    if (inCommuteOverride) {
      Serial.println("Hub: commute window ended -> sleep");
      inCommuteOverride = false;
      enterSleep();
    }
  }
  wasCommuteHours = nowCommute;

  // 3. Touch wake & 10-minute inactivity sleep (outside commute hours & setup mode)
  if (!app_plant_is_setup_mode()) {
    uint32_t inactiveMs = 0;
    if (bsp_lvgl_lock(50)) {
      inactiveMs = lv_disp_get_inactive_time(NULL);
      bsp_lvgl_unlock();
    }

    if (isScreenOff) {
      // Guard 1.2s after entering sleep so a lingering finger release doesn't immediately re-wake
      if ((millis() - lastSleepMs) > 1200UL && inactiveMs < 1000UL) {
        inCommuteOverride = false;
        wakeIntoApp(lastManualApp, /*autoWakePi=*/!nowCommute);
      }
    } else if (!nowCommute) {
      if (inactiveMs >= IDLE_SLEEP_TIMEOUT_MS) {
        enterSleep();
      }
    }
  }

  // 4. Active app tick
  if (!isScreenOff) {
    if (activeApp == APP_PLANT) {
      app_plant_loop(true);
    } else {
      app_cta_loop(true);
    }
  }

  vTaskDelay(pdMS_TO_TICKS(25));
}
