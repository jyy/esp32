#ifndef APP_CTA_H
#define APP_CTA_H

#include <stdbool.h>

void app_cta_init(void);
void app_cta_enter(bool auto_wake_pi);
void app_cta_exit(void);
void app_cta_on_sleep(void);
void app_cta_on_wake(bool auto_wake_pi);
void app_cta_loop(bool is_awake);

#endif // APP_CTA_H
