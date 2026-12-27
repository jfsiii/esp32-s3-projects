#pragma once
// The liquid written in Blood, behind the same names as fluid.h. The code is in liquid/, and liquid/build.py makes
// liquid.h and the library. The memory belongs to these classes; Blood only works on it.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "liquid.h"

namespace fluid {

constexpr int SCREEN = 466;
constexpr float CENTER = SCREEN / 2.0f;
constexpr float DISH = 227.0f;
constexpr int COUNT = std::size(decltype(liquid_Dish::particles){});

using Particle = liquid_Particle;
using Spot = liquid_Spot;

// liquid_World with starting values.
struct World {
  float tilt_x = 0, tilt_y = 0;
  float spin = 0;
  float finger_x = 0, finger_y = 0;
  bool touched = false;
  float loudness = 0;
  uint32_t liquid = 0, pull = 0;  // liquid/dish.blood has what the numbers mean
};

using Feel = liquid_Feel;

class Dish : public liquid_Dish {
 public:
  Dish() : liquid_Dish{} {}
  void pour() { liquid_pour(this); }
  void step(const World &world) {
    const liquid_World same{world.tilt_x,   world.tilt_y,  world.spin,    world.finger_x,
                            world.finger_y, world.touched, world.loudness, world.liquid, world.pull};
    liquid_step(this, &same);
  }
  void step_as(const World &world, const Feel &feel) {
    const liquid_World same{world.tilt_x,   world.tilt_y,  world.spin,    world.finger_x,
                            world.finger_y, world.touched, world.loudness, world.liquid, world.pull};
    liquid_step_as(this, &same, &feel);
  }
  void copy_spots(Spot *spots) const { liquid_spots(this, spots, COUNT); }
  void splash(float x, float y, float force) { liquid_splash(this, x, y, force); }
};

class Surface : public liquid_Surface {
 public:
  static constexpr int CELL = 4;
  static constexpr int GRID = SCREEN / CELL + 3;
  struct Extent : liquid_Extent {
    Extent() : liquid_Extent{INT16_MAX, -1} {}
    void include(int left, int right) {
      from = std::min<int>(from, left);
      to = std::max<int>(to, right);
    }
  };
  Surface() : liquid_Surface{} { liquid_dry(this); }
  void lay(const Spot *spots) { liquid_lay(this, spots, COUNT); }
  void smooth(int passes) { liquid_smooth(this, passes); }
};

class Shine : public liquid_Shine {
 public:
  void mercury() { liquid_mercury(this); }
  void blood() { liquid_blood(this); }
};

class Painter : liquid_Painter {
 public:
  static constexpr int BAND = Surface::CELL;
  static constexpr int BANDS = (SCREEN + BAND - 1) / BAND;
  Painter() : liquid_Painter{} { look_from(0, 0); }
  void look_from(float tilt_x, float tilt_y) { liquid_look_from(this, tilt_x, tilt_y); }
  static Surface::Extent wet_pixels(const Surface &surface, int band) {
    Surface::Extent pixels;
    liquid_wet_pixels(&surface, band, &pixels);
    return pixels;
  }
  static void span(int band, int *left, int *width) {
    int32_t from, wide;
    liquid_span(band, &from, &wide);
    *left = from;
    *width = wide;
  }
  void paint(const Surface &surface, const Shine &shine, int band, int left, int width, uint16_t *pixels) {
    const int rows = std::min(BAND, SCREEN - band * BAND);
    liquid_paint(this, &surface, &shine, band, left, width, pixels, width * rows);
  }
};

// hear() runs on the microphone's own task, so what it finds is copied for the others.
class Ear {
 public:
  Ear() { liquid_listen(&ear_); }
  void hear(const int16_t *samples, size_t count) {
    liquid_hear(&ear_, samples, count);
    loudness_ = ear_.loudness;
    level_ = ear_.level;
    room_ = ear_.room;
  }
  float loudness() const { return loudness_; }
  float level() const { return level_; }
  float room() const { return room_; }

 protected:
  liquid_Ear ear_{};
  std::atomic<float> loudness_{0}, level_{0}, room_{-1000};
};

}  // namespace fluid
