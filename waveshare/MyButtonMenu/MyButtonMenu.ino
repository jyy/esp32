#include <Arduino.h>
#include "lvgl.h"
#include "bsp_lvgl_port.h"
#include "./src/port_bsp/i2c_bsp.h"
#include "./src/port_bsp/axp2101_bsp.h"

I2cMasterBus I2cMasterBus_(GPIO_NUM_7, GPIO_NUM_8, I2C_NUM_0);

// Forward declarations for menu state functions
void show_main_menu();
void show_purchase_menu();
void show_action_screen(const char* message);

// This function processes all button clicks and routes them to the correct action
static void handle_menu_click(const char* btn_text) {
    Serial.print("Menu Clicked: ");
    Serial.println(btn_text);
    
    // Main Menu Actions
    if (strcmp(btn_text, "Purchase parking  >") == 0) {
        show_purchase_menu(); // DRILL DOWN
    } 
    else if (strcmp(btn_text, "Show last parking") == 0) {
        show_action_screen("Displaying Last QR..."); // ACTION
    } 
    else if (strcmp(btn_text, "Turn off") == 0) {
        show_action_screen("Powering Off..."); // ACTION
        
        // Let the screen draw the "Powering Off..." message
        lv_timer_handler(); 
        delay(1000); // Wait 1 second so the user sees it
        
        // Shut down the AXP2101 PMIC, which kills power to the screen and the ESP32!
        Custom_PmicShutdown(); 
    } 
    
    // Purchase Sub-Menu Actions
    else if (strcmp(btn_text, "Today") == 0) {
        show_action_screen("Fetching QR for Today..."); // ACTION
    } 
    else if (strcmp(btn_text, "Tomorrow") == 0) {
        show_action_screen("Fetching QR for Tomorrow..."); // ACTION
    } 
    
    // Universal Back Button
    else if (strcmp(btn_text, "Back") == 0) {
        show_main_menu(); // GO BACK UP
    }
}

// LVGL Event Callback
static void btn_event_cb(lv_event_t * e) {
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        lv_obj_t * btn = lv_event_get_target(e);
        lv_obj_t * label = lv_obj_get_child(btn, 0);
        const char* btn_text = lv_label_get_text(label);
        
        handle_menu_click(btn_text);
    }
}

// Reusable function to draw a menu screen
void draw_menu(const char* title, const char** items, int count) {
    // CRITICAL FIX: Create a brand new screen instead of cleaning the active one.
    // Deleting buttons while inside their own click event handler causes LVGL memory corruption and delays!
    lv_obj_t * new_scr = lv_obj_create(NULL); 
    
    // Setup background and flex layout
    lv_obj_set_style_bg_color(new_scr, lv_color_hex(0x222222), LV_PART_MAIN);
    lv_obj_set_flex_flow(new_scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(new_scr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(new_scr, 15, 0); // Gap between items

    // Add Menu Title
    lv_obj_t * title_label = lv_label_create(new_scr);
    lv_label_set_text(title_label, title);
    lv_obj_set_style_text_color(title_label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_pad_bottom(title_label, 15, 0);

    // Create buttons for each item
    for(int i = 0; i < count; i++) {
        lv_obj_t * btn = lv_btn_create(new_scr);
        lv_obj_set_size(btn, 320, 70); 
        lv_obj_add_event_cb(btn, btn_event_cb, LV_EVENT_ALL, NULL);
        
        // Make the "Back" button look slightly different (Dark Grey)
        if (strcmp(items[i], "Back") == 0) {
             lv_obj_set_style_bg_color(btn, lv_color_hex(0x555555), 0);
        }
        
        lv_obj_t * label = lv_label_create(btn);
        lv_label_set_text(label, items[i]);
        lv_obj_center(label);
    }
    
    // Load the new screen and automatically safely delete the old one
    lv_scr_load_anim(new_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
}

// Screen generators
void show_main_menu() {
    // Notice the ">" indicator to let the user know it goes deeper
    const char* items[] = {"Purchase parking  >", "Show last parking", "Turn off"};
    draw_menu("MAIN MENU", items, 3);
}

void show_purchase_menu() {
    const char* items[] = {"Today", "Tomorrow", "Back"};
    draw_menu("PURCHASE", items, 3);
}

void show_action_screen(const char* message) {
    lv_obj_t * new_scr = lv_obj_create(NULL);
    
    // Action screens get a dark blue background
    lv_obj_set_style_bg_color(new_scr, lv_color_hex(0x002244), LV_PART_MAIN);
    
    lv_obj_t * label = lv_label_create(new_scr);
    lv_label_set_text(label, message);
    lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(label);
    
    // Provide a way to get back to the menu!
    lv_obj_t * btn = lv_btn_create(new_scr);
    lv_obj_set_size(btn, 200, 60); 
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -40); // Stick it to the bottom
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x555555), 0);
    lv_obj_add_event_cb(btn, btn_event_cb, LV_EVENT_ALL, NULL);
    
    lv_obj_t * btn_label = lv_label_create(btn);
    lv_label_set_text(btn_label, "Back");
    lv_obj_center(btn_label);
    
    // Load the new screen and automatically safely delete the old one
    lv_scr_load_anim(new_scr, LV_SCR_LOAD_ANIM_NONE, 0, 0, true);
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Custom_PmicPortInit(&I2cMasterBus_, 0x34);
  bsp_lvgl_init(I2cMasterBus_);
  
  if (bsp_lvgl_lock(0)) {
    // Start at the root menu
    show_main_menu();
    bsp_lvgl_unlock();
  }
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(100));
}