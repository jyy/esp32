# Desk Hub (Plant Monitor + CTA Bus Tracker) — Waveshare ESP32-C6-Touch-AMOLED-2.16

Modular multi-app sketch combining your Xiaomi Mi Flora BLE **Plant Monitor** and live 20 FPS **CTA Bus Tracker** AMOLED mirror (streaming from the Raspberry Pi's `/api/stream.bin`).

## Files
- `desk-hub.ino` — App lifecycle, physical button switching, commute schedule (`6:30–8:30 AM M–F`), touch-to-wake, and 10-minute sleep timeout.
- `app_types.h` — Shared `AppId` enum (`APP_PLANT`, `APP_CTA`; add future apps here).
- `app_plant.h/.cpp` — Mi Flora BLE setup/monitor UI, silent 15-min background scan while asleep, automatic BLE pause during CTA Wi-Fi streaming.
- `app_cta.h/.cpp` — Persistent `/api/stream.bin?fps=20` client with 2-px-aligned `16×16` glowing-LED dirty-tile rendering, native CO5300 brightness (`amoled_brightness`), and automatic `/wakeup` when opened outside commute hours.
- `bsp_lvgl_port.h/.cpp`, `lcd_touch.h/.cpp`, `user_config.h`, `src/` — Verified Waveshare 2.16" AMOLED BSP + direct bitmap helper.
- `secrets.h` — Wi-Fi credentials (and optional `#define CTA_PI_HOST "192.168.1.210"` / `#define CTA_PI_PORT 8080`).

## Behavior
- **6:30–8:30 AM Mon–Fri (Chicago CST/CDT):** Automatically wakes and displays the **CTA Bus Tracker**, then sleeps at 8:30 AM without overwriting your manual app choice.
- **Outside commute hours:** Starts/stays blank (AMOLED off) to prevent burn-in.
  - **Tap screen** to wake into the last manually selected app (**Plant Monitor** by default on first boot).
  - **Press physical button** (`KEY` GPIO 10 or `BOOT` GPIO 9) while awake to switch between **Plant Monitor** and **CTA Bus Tracker** (saved in NVS across sleep/reboots).
  - Switching to or waking into **CTA Bus Tracker** outside commute hours automatically pings `GET /wakeup` on the Pi so both displays wake for 10 minutes.
  - **10-minute inactivity timeout** returns the screen to blank sleep.

## Arduino IDE Settings
Same as `plant-monitor`:
- **Board:** `ESP32C6 Dev Module`
- **USB CDC On Boot:** `Enabled`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`
- **Libraries:** `lvgl` (8.x with Montserrat 24/32/48 enabled), `XPowersLib`
