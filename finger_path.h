#pragma once
#include <cstdlib>
#include "esphome/components/lvgl/lvgl_esphome.h"

// How far the current touch has moved from where it began. The screen has about 10 pixels per mm.
struct FingerPath {
  static constexpr int SLIDE = 30;
  static constexpr int SWIPE = 60;
  lv_point_t start{};

  lv_point_t travel() const {
    lv_point_t now;
    lv_indev_get_point(lv_indev_active(), &now);
    return {now.x - start.x, now.y - start.y};
  }
  bool slid() const {
    const lv_point_t moved = travel();
    return std::abs(moved.x) > SLIDE || std::abs(moved.y) > SLIDE;
  }
  // 1 for the next player (finger moved left), -1 for the previous one, 0 when it wasn't a swipe.
  int swipe_step() const {
    const lv_point_t moved = travel();
    if (std::abs(moved.x) < SWIPE || std::abs(moved.x) < std::abs(moved.y))
      return 0;
    return moved.x < 0 ? 1 : -1;
  }
};

inline FingerPath finger_path;
