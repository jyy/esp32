# Plant Monitor for Waveshare ESP32-C6-Touch-AMOLED-2.16

This project scans for Xiaomi Mi Flora BLE plant sensors and displays the moisture and temperature on a 2.16" AMOLED screen.

## Setup Instructions

1.  **Libraries Required:**
    Ensure you have the following installed in your Arduino IDE:
    *   `lvgl` (Version 8.x)
    *   `XPowersLib` (For AXP2101 PMIC)
2.  **LVGL Configuration:**
    Because the 480x480 screen is high-resolution, the default font will look very small. To fix this, you must edit `lv_conf.h` (typically in `~/Documents/Arduino/libraries/lvgl/`) and set the following to `1`:
    ```c
    #define LV_FONT_MONTSERRAT_20 1
    #define LV_FONT_MONTSERRAT_24 1
    #define LV_FONT_MONTSERRAT_28 1
    #define LV_FONT_MONTSERRAT_32 1
    #define LV_FONT_MONTSERRAT_48 1
    ```
    Once enabled, uncomment the `lv_obj_set_style_text_font(...)` lines inside `plant-monitor.ino` to use the larger fonts!
3.  **Compilation Settings:**
    *   **Board:** ESP32C6 Dev Module
    *   **USB CDC On Boot:** `Enabled`
    *   **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`

## Usage
*   **First Boot:** The device will enter Setup Mode. Wait for the list to populate with nearby Flora sensors, select yours, and tap **Save**.
*   **Monitor Mode:** The device will continuously scan for your selected sensor.
*   **Sleep:** After 30 seconds of inactivity, the AMOLED screen turns off and the ESP32 enters deep sleep. Tap the screen to wake it up!