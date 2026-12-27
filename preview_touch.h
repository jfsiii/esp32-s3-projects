#pragma once
#include "esphome/components/lvgl/lvgl_esphome.h"

// A scripted finger for the headless preview, so taps go through LVGL's real hit testing.
inline struct { int32_t x, y; bool down; } finger{0, 0, false};

inline void install_finger() {
  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_long_press_time(indev, 800);
  lv_indev_set_read_cb(indev, [](lv_indev_t *, lv_indev_data_t *data) {
    data->point.x = finger.x;
    data->point.y = finger.y;
    data->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  });
}
