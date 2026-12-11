#ifndef BSP_LVGL_PORT_H
#define BSP_LVGL_PORT_H

#include <stdint.h>
#include <stdbool.h>
#include "./src/port_bsp/i2c_bsp.h"

bool bsp_lvgl_lock(int timeout_ms);
void bsp_lvgl_unlock(void);
void bsp_lvgl_init(I2cMasterBus& i2cbus);

void Lcd_SetBacklight(uint8_t brightness);

// When direct mode is enabled, LVGL skips flushing to the LCD while still polling touch/timers.
void bsp_lvgl_set_direct_mode(bool direct);

// Synchronous DMA-safe direct panel helpers (caller MUST hold bsp_lvgl_lock() and pass 2-px-aligned coords)
void bsp_lcd_draw_bitmap(int x1, int y1, int x2_excl, int y2_excl, const void *color_data);
void bsp_lcd_fill_black(void);

#endif // !BSP_LVGL_PORT_H
