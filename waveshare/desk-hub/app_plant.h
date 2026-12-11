#ifndef APP_PLANT_H
#define APP_PLANT_H

#include <stdbool.h>

void app_plant_init(void);
void app_plant_enter(void);
void app_plant_exit(void);
void app_plant_on_sleep(void);
void app_plant_on_wake(void);
void app_plant_loop(bool is_awake);
void app_plant_set_radio_paused(bool paused);
bool app_plant_is_setup_mode(void);

#endif // APP_PLANT_H
