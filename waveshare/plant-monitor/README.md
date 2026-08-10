# Plant Monitor for Waveshare ESP32-C6-Touch-AMOLED-2.16

This project scans for Xiaomi Mi Flora BLE plant sensors and displays the real-time moisture status on a high-resolution 2.16" AMOLED screen. It features a clean, highly readable interface with large custom images that switch based on the plant's needs.

## Setup Instructions

1.  **Libraries Required:**
    Ensure you have the following installed in your Arduino IDE:
    *   `lvgl` (Version 8.x)
    *   `XPowersLib` (For the AXP2101 PMIC chip)
2.  **LVGL Configuration (Important):**
    Because the 480x480 screen is incredibly high-resolution, the default LVGL fonts will look very small. To compile this project properly, you **must** edit your `lv_conf.h` file (typically located in `~/Documents/Arduino/libraries/lvgl/lv_conf.h` or `~/Documents/Arduino/libraries/lv_conf.h`) and enable the larger fonts by setting the following to `1`:
    ```c
    #define LV_FONT_MONTSERRAT_24 1
    #define LV_FONT_MONTSERRAT_32 1
    #define LV_FONT_MONTSERRAT_48 1
    ```
3.  **Compilation Settings:**
    *   **Board:** ESP32C6 Dev Module
    *   **USB CDC On Boot:** `Enabled` *(Crucial for Serial debugging on this board)*
    *   **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`

## Usage
*   **First Boot (Setup Mode):** The device will boot into Setup Mode. A background BLE scan will run, and the screen will populate a scrollable wheel with the MAC addresses of nearby Mi Flora sensors. Select your sensor and tap **Save**.
*   **Monitor Mode:** The device will fetch data from your selected sensor. It displays a custom image (`happy.c` for >= 15% moisture, `sad.c` for < 15%), the status text, and the precise moisture percentage.
*   **Smart Suspend (Battery Saving):** After 30 seconds of inactivity, the device enters a specialized "Fake Sleep" state:
    *   The AMOLED screen goes completely black (saving power and preventing burn-in).
    *   The background BLE scanning task completely halts to save significant battery life.
    *   The touch controller remains active.
*   **Wake Up:** Simply tap the black screen. The display will instantly turn back on, displaying a "Fetching data..." message while the BLE radio spins back up to grab the freshest broadcast from your sensor.

## Assets
This project utilizes pre-compiled C-arrays (`happy.c`, `sad.c`) generated via the LVGL Image Converter to preserve alpha-channel transparency for the status icons.