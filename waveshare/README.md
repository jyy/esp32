# Waveshare ESP32-C6 Projects

This directory contains projects and firmware for Waveshare ESP32-C6 development boards.

## Device Details
**Current Target Device:** Waveshare ESP32-C6-Touch-AMOLED-2.16
* **Microcontroller:** ESP32-C6 (Wi-Fi 6, BLE 5)
* **Display:** 2.16-inch AMOLED (480x480)
* **Display Driver:** CO5300 (QSPI)
* **Touch Driver:** CST9220 (I2C)
* **Power Management (PMIC):** AXP2101 (I2C)
* **IMU:** QMI8658 (I2C)

---

## Prerequisites (Libraries & Core)

Before compiling, ensure your Arduino environment is configured correctly.

1. **Install ESP32 Core:** 
   Add `https://espressif.github.io/arduino-esp32/package_esp32_index.json` to your Arduino IDE Preferences and install the **esp32** core by Espressif Systems (v3.3.11 or newer).
2. **Required Libraries:** 
   The AMOLED screen requires specific hardware initialization. Ensure the following are in your Arduino `libraries` folder:
   * **LVGL (v8.x)** (Requires a custom `lv_conf.h` placed in the `libraries/lvgl` folder)
   * **XPowersLib** (For the AXP2101 PMIC chip to turn on the screen)
   
*(Note: If you clone the official Waveshare repository for this board, you can copy their provided `01_Arduino_Libraries` directly into your local `~/Documents/Arduino/libraries/` folder).*

---

## Compiling & Uploading

Because LVGL GUI applications are large, and because this board uses the C6's native USB for serial, **you must use specific build flags/options.**

### Option A: Using Arduino IDE

1. Open your `.ino` sketch.
2. Go to **Tools > Board** and select **ESP32C6 Dev Module** (under `esp32`).
3. Set the following critical settings in the **Tools** menu:
   * **USB CDC On Boot:** `Enabled` *(Without this, `Serial.print` will not work!)*
   * **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)` *(Without this, LVGL sketches will run out of program space).*
4. Select your **Port** (e.g., `/dev/cu.usbmodem1101`).
5. Click **Upload**.

### Option B: Using Arduino CLI

If you prefer the command line, use the exact FQBN (`esp32:esp32:esp32c6`) and pass the necessary board options (`CDCOnBoot=cdc,PartitionScheme=huge_app`).

**Compile:**
```bash
arduino-cli compile --fqbn esp32:esp32:esp32c6 --board-options "CDCOnBoot=cdc,PartitionScheme=huge_app" ./MyButtonMenu
```

**Upload:**
```bash
arduino-cli upload -p /dev/cu.usbmodem1101 --fqbn esp32:esp32:esp32c6 --board-options "CDCOnBoot=cdc,PartitionScheme=huge_app" ./MyButtonMenu
```

**Combined (Compile & Upload in one step):**
```bash
arduino-cli compile --upload -p /dev/cu.usbmodem1101 --fqbn esp32:esp32:esp32c6 --board-options "CDCOnBoot=cdc,PartitionScheme=huge_app" ./MyButtonMenu
```

---

## Troubleshooting & Gotchas

* **Screen remains completely black after upload:** The AMOLED screen requires power from the AXP2101 PMIC chip before it will accept drawing commands. Ensure your `setup()` function includes `Custom_PmicPortInit()` before calling `bsp_lvgl_init()`.
* **Serial output not showing:** The ESP32-C6 connects directly to USB, bypassing traditional UART chips. Ensure `USB CDC On Boot` is `Enabled` during compilation, otherwise, the internal USB peripheral won't route standard serial text to your computer.
* **LVGL Crashing/Rebooting:** LVGL is not completely thread-safe by default. If you are updating the UI from a background task or loop, you must wrap your drawing calls in `bsp_lvgl_lock(0)` and `bsp_lvgl_unlock()`.
* **Port Busy Error:** If `arduino-cli upload` fails with a "Resource busy" error, you likely have a `screen` session open monitoring the serial port. Close it (or run `killall screen` on macOS) before attempting to upload.