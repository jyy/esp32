#ifndef APP_TYPES_H
#define APP_TYPES_H

#include <stdint.h>

enum AppId : uint8_t {
  APP_PLANT = 0,
  APP_CTA   = 1,
  APP_COUNT = 2
};

inline const char *app_name(AppId id) {
  switch (id) {
    case APP_PLANT: return "Plant Monitor";
    case APP_CTA:   return "CTA Bus Tracker";
    default:        return "Unknown";
  }
}

#endif // APP_TYPES_H
