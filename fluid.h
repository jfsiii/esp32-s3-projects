#pragma once
// A liquid in a round dish: tilt it, poke it, shout at it. No ESPHome in here, so it also runs in a plain test.
//
// The particle forces are ported from the fluid on Blood's website, site/airlock/ink.blood in
// https://github.com/anomalyco/blood. MIT License, Copyright (c) 2026 Anomaly. Permission is hereby granted, free of
// charge, to any person obtaining a copy of this software and associated documentation files, to deal in the Software
// without restriction, provided this notice is included in all copies or substantial portions. The Software is
// provided "as is", without warranty of any kind.

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fluid {

constexpr int SCREEN = 466;
constexpr float CENTER = SCREEN / 2.0f;
constexpr float DISH = 227.0f;  // how far a particle's middle can get from the center
#ifndef FLUID_PARTICLES
#define FLUID_PARTICLES 512
#endif
constexpr int COUNT = FLUID_PARTICLES;

inline float inverse_sqrt(float value) {
  // The chip has no quick square root. Two Newton steps leave an error below 0.001%.
  // bit_cast, because memcpy becomes a real call on the chip, which took 15% of the physics time.
  float guess = std::bit_cast<float>(0x5f3759df - (std::bit_cast<uint32_t>(value) >> 1));
  guess *= 1.5f - 0.5f * value * guess * guess;
  return guess * (1.5f - 0.5f * value * guess * guess);
}

// Periodic sine approximation, from ink.blood.
inline float wave(float angle) {
  const float turns = angle * 0.15915494f + 0.5f;
  const float part = turns - floorf(turns) - 0.5f;
  const float y = part * (8.0f - 16.0f * fabsf(part));
  return y * (0.775f + 0.225f * fabsf(y));
}

struct Particle {
  float x, y, vx, vy, ax, ay, pressure, near;
};

struct Spot {
  float x, y;
};

// What the world does to the dish. Screen directions: x to the right, y down.
struct World {
  float tilt_x = 0, tilt_y = 0;  // gravity along the screen, in g
  float spin = 0;                // clockwise turning of the dish, in radians per second
  float finger_x = 0, finger_y = 0;
  bool touched = false;
  float loudness = 0;            // 0 quiet, 1 shouting
  uint32_t liquid = 0, pull = 0;  // only the Blood liquid has more than one
};

class Dish {
 public:
  Particle particles[COUNT];

  void pour() {
    for (int i = 0; i < COUNT; i++) {
      const float angle = i * 2.3999632f;
      const float r = 150.0f * sqrtf((i + 0.5f) / COUNT);
      particles[i] = {CENTER + r * wave(angle), CENTER + r * wave(angle + 1.570796f), 0, 0, 0, 0, 0, 0};
    }
  }

  // Moves everything on by 1/60 s.
  void step(const World &input) {
    // A sensor that has nothing to say yet reports NaN, which would spread to every particle.
    World world = input;
    for (float *value : {&world.tilt_x, &world.tilt_y, &world.spin, &world.finger_x, &world.finger_y, &world.loudness}) {
      if (!std::isfinite(*value))
        *value = 0;
    }
    sort_into_cells();
    push_neighbours();
    touch(world);
    move(world);
    time_ += 1.0f / 60.0f;
  }

  void copy_spots(Spot *spots) const {
    for (int i = 0; i < COUNT; i++)
      spots[i] = {particles[i].x, particles[i].y};
  }

  // Throws nearby particles outward.
  void splash(float x, float y, float force) {
    for (Particle &p : particles) {
      const float dx = p.x - x, dy = p.y - y;
      const float d2 = dx * dx + dy * dy;
      const float near = std::max(0.0f, 1.0f - d2 / 14000.0f);
      const float push = force * near * near * inverse_sqrt(d2 + 120.0f);
      p.vx += dx * push;
      p.vy += dy * push;
    }
  }

 protected:
  // One interaction radius. Scaling it with the count keeps the same amount of liquid in the dish.
  static inline const float REACH = sqrtf(330000.0f / COUNT);
  static constexpr int CELLS = 34;  // per side, with an empty border; enough for 1000 particles

  Particle sorted_[COUNT];
  uint16_t first_[CELLS * CELLS + 1];
  float time_ = 0;
  float spin_ = 0;
  bool was_touched_ = false;
  float finger_x_ = 0, finger_y_ = 0;
  float move_x_ = 0, move_y_ = 0;
  float held_ = 0;
  float was_loud_ = 0;

  static int cell(const Particle &p) {
    static const float scale = 1.0f / REACH;
    return 1 + (int) (p.x * scale) + CELLS * (1 + (int) (p.y * scale));
  }

  // Keeps each cell's particles together, so the neighbours of a particle are two short runs of the array.
  void sort_into_cells() {
    memset(first_, 0, sizeof(first_));
    for (const Particle &p : particles)
      first_[cell(p) + 1]++;
    for (int i = 0; i < CELLS * CELLS; i++)
      first_[i + 1] += first_[i];
    static uint16_t next[CELLS * CELLS];
    memcpy(next, first_, sizeof(next));
    for (const Particle &p : particles)
      sorted_[next[cell(p)]++] = p;
    memcpy(particles, sorted_, sizeof(particles));
  }

  // Calls visit(i, j, closeness, 1 / distance) once for each pair within reach.
  template<typename F> void pairs(F &&visit) {
    const float reach2 = REACH * REACH, scale = 1.0f / REACH;
    for (int row = 1; row < CELLS - 1; row++) {
      for (int at = row * CELLS + 1; at < row * CELLS + CELLS - 1; at++) {
        for (int i = first_[at]; i < first_[at + 1]; i++) {
          const float x = particles[i].x, y = particles[i].y;
          const auto run = [&](int from, int to) {
            for (int j = from; j < to; j++) {
              const float dx = x - particles[j].x, dy = y - particles[j].y;
              const float d2 = dx * dx + dy * dy;
              if (d2 < reach2 && d2 > 0.00001f) {
                const float inverse = inverse_sqrt(d2);
                visit(i, j, std::max(0.0f, 1.0f - d2 * inverse * scale), inverse);
              }
            }
          };
          run(i + 1, first_[at + 2]);                          // the rest of this cell, and the one to the right
          run(first_[at + CELLS - 1], first_[at + CELLS + 2]);  // the three below
        }
      }
    }
  }

  // Double density relaxation, from ink.blood: negative pressure holds the surface together, and the shorter-range
  // term keeps a squeezed sheet from collapsing to a point.
  void push_neighbours() {
    for (Particle &p : particles)
      p.pressure = p.near = p.ax = p.ay = 0;
    pairs([this](int i, int j, float q, float) {
      const float q2 = q * q, q3 = q2 * q;
      particles[i].pressure += q2;
      particles[j].pressure += q2;
      particles[i].near += q3;
      particles[j].near += q3;
    });
    for (Particle &p : particles) {
      p.pressure = (p.pressure - 2.68f) * 0.35f;
      p.near *= 0.46f;
    }
    pairs([this](int i, int j, float q, float inverse) {
      Particle &a = particles[i], &b = particles[j];
      const float push = q * (a.pressure + b.pressure + q * (a.near + b.near)) * inverse;
      const float mix = 0.16f * q * q;
      const float fx = (a.x - b.x) * push + (b.vx - a.vx) * mix;
      const float fy = (a.y - b.y) * push + (b.vy - a.vy) * mix;
      a.ax += fx;
      a.ay += fy;
      b.ax -= fx;
      b.ay -= fy;
    });
  }

  // A tap splashes, a drag stirs, and a still finger draws the liquid in.
  void touch(const World &world) {
    move_x_ = move_y_ = 0;
    if (world.touched && !was_touched_) {
      splash(world.finger_x, world.finger_y, 9.0f);
      held_ = 0;
    } else if (world.touched) {
      move_x_ = std::clamp(world.finger_x - finger_x_, -40.0f, 40.0f);
      move_y_ = std::clamp(world.finger_y - finger_y_, -40.0f, 40.0f);
      held_ += 1.0f / 60.0f;
    }
    was_touched_ = world.touched;
    finger_x_ = world.finger_x;
    finger_y_ = world.finger_y;
  }

  void move(const World &world) {
    float middle_x = 0, middle_y = 0;
    for (const Particle &p : particles) {
      middle_x += p.x;
      middle_y += p.y;
    }
    middle_x /= COUNT;
    middle_y /= COUNT;

    // Real gravity would need you to stand it up before much happened. This makes 15 degrees do 60% of the most.
    const float tilt2 = world.tilt_x * world.tilt_x + world.tilt_y * world.tilt_y;
    const float strength = GRAVITY * inverse_sqrt(tilt2 + 0.12f);
    const float gx = world.tilt_x * strength, gy = world.tilt_y * strength;
    // Lying flat, slow tides keep it alive and a weak spring keeps it off the wall. Tilting drowns both.
    const float flat = std::max(0.0f, 1.0f - 40.0f * tilt2);
    const float pull = held_ > 0.35f && was_touched_ ? 0.006f : 0.0f;
    // The liquid lags behind when the dish turns under it.
    const float lag = (world.spin - spin_) * (1.0f / 60.0f);
    spin_ = world.spin;
    // A sudden sound jolts it, and a lasting one raises a crown that slowly turns.
    const float jolt = std::max(0.0f, world.loudness - was_loud_ - 0.12f) * 9.0f;
    was_loud_ = std::max(world.loudness, was_loud_ * 0.93f);
    const float crown = world.loudness * 0.62f;

    for (Particle &p : particles) {
      const float x = p.x - CENTER, y = p.y - CENTER;
      const float tide = wave(0.013f * y + time_ * 0.71f + x * 0.005f);
      const float eddy = wave(0.015f * x - time_ * 0.93f + y * 0.007f);
      float ax = p.ax + gx + flat * (0.030f * tide - 0.012f * eddy - x * 0.0008f);
      float ay = p.ay + gy + flat * (0.030f * eddy - 0.012f * tide - y * 0.0008f);

      if (world.loudness > 0.0f || jolt > 0.0f) {
        const float ox = p.x - middle_x, oy = p.y - middle_y;
        const float inverse = inverse_sqrt(ox * ox + oy * oy + 400.0f);
        const float ux = ox * inverse, uy = oy * inverse;
        // Real and imaginary parts of (ux + i uy)^5 give five petals without an arctangent.
        const float c2 = ux * ux - uy * uy, s2 = 2 * ux * uy;
        const float c4 = c2 * c2 - s2 * s2, s4 = 2 * c2 * s2;
        const float c5 = c4 * ux - s4 * uy, s5 = s4 * ux + c4 * uy;
        const float petal = c5 * wave(time_ * 1.9f + 1.570796f) + s5 * wave(time_ * 1.9f);
        const float kick = crown * (0.15f + petal) + jolt * (0.6f + 0.4f * petal);
        // Standing up, it also has to beat gravity, which it does in columns.
        const float column = wave((x * world.tilt_y - y * world.tilt_x) * 0.045f + time_ * 2.6f);
        const float rise = world.loudness * std::max(0.0f, 0.5f + 1.9f * column) + 2.0f * jolt;
        ax += ux * kick - gx * rise;
        ay += uy * kick - gy * rise;
      }

      float vx = p.vx + ax - p.vx * 0.016f + lag * y;
      float vy = p.vy + ay - p.vy * 0.016f - lag * x;
      if (was_touched_) {
        const float dx = finger_x_ - p.x, dy = finger_y_ - p.y;
        const float d2 = dx * dx + dy * dy;
        const float near = std::max(0.0f, 1.0f - d2 / 9000.0f);
        const float flick = near * near * 0.16f;
        const float draw = pull / (1.0f + d2 / 12000.0f);
        vx += move_x_ * flick + dx * draw;
        vy += move_y_ * flick + dy * draw;
      }
      const float slow = inverse_sqrt(1.0f + (vx * vx + vy * vy) * 0.004f);
      p.vx = vx * slow;
      p.vy = vy * slow;
      p.x += p.vx;
      p.y += p.vy;
      hold_in(p);
    }
  }

  static void hold_in(Particle &p) {
    const float x = p.x - CENTER, y = p.y - CENTER;
    const float r2 = x * x + y * y;
    if (r2 <= DISH * DISH)
      return;
    const float inverse = inverse_sqrt(r2);
    const float ux = x * inverse, uy = y * inverse;
    p.x = CENTER + ux * DISH;
    p.y = CENTER + uy * DISH;
    const float outward = p.vx * ux + p.vy * uy;
    if (outward > 0) {  // a little bounce
      p.vx -= 1.25f * outward * ux;
      p.vy -= 1.25f * outward * uy;
    }
  }

  static constexpr float GRAVITY = 0.45f;
};

// Turns the particles into a glossy surface, on a grid of 4 pixel cells. Whole numbers, because two grids of floats
// would leave the chip too little fast memory.
class Surface {
 public:
  static constexpr int CELL = 4;
  static constexpr int GRID = SCREEN / CELL + 3;
  static constexpr int MASS = 2048, HEIGHT = 16384;  // what 1.0 is stored as

  uint16_t mass[GRID * GRID];    // how much liquid is here
  uint16_t height[GRID * GRID];  // a domed surface over it

  // The columns of a row that can hold liquid.
  struct Extent {
    int16_t from = INT16_MAX, to = -1;
    void include(int left, int right) {
      from = std::min<int>(from, left);
      to = std::max<int>(to, right);
    }
  };
  Extent wet[GRID];

  // Drops each particle on the four nearest cells and blurs the lot, which costs the same however many particles
  // overlap. The blur's size suits 512 particles.
  void lay(const Spot *spots) {
    memset(mass, 0, sizeof(mass));
    memcpy(was_wet_, wet, sizeof(wet));
    Extent dropped[GRID];
    for (int n = 0; n < COUNT; n++) {
      const int x = (int) (spots[n].x * (16.0f / CELL)) + 16, y = (int) (spots[n].y * (16.0f / CELL)) + 16;
      const int i = std::clamp(x >> 4, 0, GRID - 2), j = std::clamp(y >> 4, 0, GRID - 2);
      const int right = x & 15, down = y & 15;
      uint16_t *cell = &mass[j * GRID + i];
      cell[0] += (16 - right) * (16 - down);
      cell[1] += right * (16 - down);
      cell[GRID] += (16 - right) * down;
      cell[GRID + 1] += right * down;
      dropped[j].include(i, i + 1);
      dropped[j + 1].include(i, i + 1);
    }
    Extent all;
    for (int j = 0; j < GRID; j++) {
      wet[j] = {};
      for (int k = std::max(0, j - SPREAD); k <= std::min(GRID - 1, j + SPREAD); k++)
        wet[j].include(dropped[k].from, dropped[k].to);
      if (wet[j].to < 0)
        continue;
      wet[j].from = std::max(0, wet[j].from - SPREAD);
      wet[j].to = std::min(GRID - 1, wet[j].to + SPREAD);
      all.include(wet[j].from, wet[j].to);
      if (dropped[j].to >= 0)
        blur_row(&mass[j * GRID], std::max(0, dropped[j].from - SPREAD), std::min(GRID - 1, dropped[j].to + SPREAD));
    }
    if (all.to >= 0)
      blur_columns(all.from, all.to);
  }

  // Each cell heads for the average of its neighbours plus a lift, so the surface curves up from the edge and levels
  // off inside. It starts from the last frame, so a few passes are enough.
  void smooth(int passes) {
    constexpr uint32_t KEEP = 0.955f * 65536, LIFT = 0.045f * 0.35f * HEIGHT;
    constexpr uint32_t LIFT_PER_MASS = 0.045f * 0.24f * HEIGHT / MASS * 65536;
    constexpr int DRY = 0.15f * MASS, MOST = 6 * MASS;
    for (int pass = 0; pass < passes; pass++) {
      for (int j = 1; j < GRID - 1; j++) {
        uint16_t *h = &height[j * GRID];
        const uint16_t *m = &mass[j * GRID];
        // What was wet a moment ago needs clearing.
        const int from = std::max<int>(1, std::min(wet[j].from, was_wet_[j].from));
        const int to = std::min<int>(GRID - 2, std::max(wet[j].to, was_wet_[j].to));
        for (int i = from; i <= to; i++) {
          const int depth = m[i] - DRY;
          if (depth <= 0) {
            h[i] = 0;
            continue;
          }
          const uint32_t average = (uint32_t) (h[i - 1] + h[i + 1] + h[i - GRID] + h[i + GRID]) >> 2;
          uint32_t next = (average * KEEP >> 16) + LIFT + (std::min<uint32_t>(m[i], MOST) * LIFT_PER_MASS >> 16);
          const int part = (int) (0.55f * MASS) + depth / 2;  // eases in from the edge
          if (part < MASS)
            next = next * part / MASS;
          h[i] = next;
        }
      }
    }
  }

 protected:
  static constexpr int SPREAD = 5;  // how far the two blurs reach: 2 cells and 3 cells
  Extent was_wet_[GRID];
  uint32_t recent_[8][GRID], five_[GRID], seven_[GRID];

  // Averages over 5 cells and then over 7, with running sums. Two boxes in a row make a smooth bump.
  static void blur_row(uint16_t *row, int from, int to) {
    uint32_t in[GRID + 16] = {}, once[GRID + 16] = {};
    for (int i = from; i <= to; i++)
      in[i + 8] = row[i];
    uint32_t five = 0, seven = 0;
    // `once` at i needs `in` up to i + 2, and the result at i needs `once` up to i + 3.
    for (int i = from - 3; i <= to + 3; i++) {
      five += in[i + 8 + 2] - in[i + 8 - 3];
      once[i + 8] = five;
    }
    for (int i = from - 3; i <= to + 3; i++) {
      seven += once[i + 8];
      if (i - 3 >= from) {
        row[i - 3] = std::min<uint32_t>(seven >> 1, 65535);
        seven -= once[i + 8 - 6];
      }
    }
  }

  // The same downward for every column at once. By the time a row is written, its old value is no longer needed.
  void blur_columns(int from, int to) {
    // Makes one particle add up to what (1 - r^2)^3 * MASS would over a radius of 7.3 cells.
    constexpr uint32_t PER_PARTICLE = 256 * 35 / 2 * 35, WANTED = 85700;
    constexpr uint32_t SCALE = (uint64_t) WANTED * 65536 / PER_PARTICLE;
    memset(recent_, 0, sizeof(recent_));
    memset(five_, 0, sizeof(five_));
    memset(seven_, 0, sizeof(seven_));
    for (int j = 0; j < GRID + SPREAD; j++) {
      const uint16_t *in = j < GRID ? &mass[j * GRID] : nullptr;
      uint16_t *out = j >= SPREAD ? &mass[(j - SPREAD) * GRID] : nullptr;
      uint32_t *newest = recent_[j & 7];
      const uint32_t *oldest = recent_[(j + 1) & 7];
      for (int i = from; i <= to; i++) {
        const uint32_t five = five_[i] + (in ? in[i] : 0);
        five_[i] = five - (out ? out[i] : 0);
        seven_[i] += five - oldest[i];
        newest[i] = five;
        if (out)
          out[i] = std::min<uint32_t>(((seven_[i] >> 4) * (SCALE >> 2)) >> 10, 65535);
      }
    }
  }
};

// Colors by which way the surface faces: a picture of a shiny ball, looked up by its slope.
class Shine {
 public:
  static constexpr int BITS = 6, SIZE = 1 << BITS;
  uint16_t colors[SIZE * SIZE];  // RGB565, high byte first as the screen wants it

  static uint16_t pack(float r, float g, float b) {
    const auto level = [](float v, int most) { return (int) (std::clamp(v, 0.0f, 1.0f) * most + 0.5f); };
    const uint16_t color = level(r, 31) << 11 | level(g, 63) << 5 | level(b, 31);
    return color >> 8 | color << 8;
  }

  void mercury() {
    fill([](float nx, float ny, float nz, float *rgb) {
      // A bright sky over a dark floor, with a hard horizon, is what makes it read as metal.
      const float up = -ny * 0.85f - nx * 0.35f;
      const float sky = smooth(0.00f, 0.55f, up), floor = smooth(0.02f, -0.55f, up);
      const float window = smooth(0.08f, 0.20f, up) * smooth(0.42f, 0.28f, up);
      const float bounce = smooth(0.70f, 0.95f, -up);
      float light = 0.40f + 0.42f * sky - 0.30f * floor + 0.16f * window + 0.45f * bounce;
      light *= 0.45f + 0.55f * smooth(0.10f, 0.45f, nz);
      const float spot = glint(nx, ny, nz, -0.42f, -0.55f, 60) + 0.35f * glint(nx, ny, nz, 0.45f, 0.35f, 24);
      rgb[0] = light * 0.93f + spot;
      rgb[1] = light * 0.98f + spot;
      rgb[2] = light * 1.10f + spot;
    });
  }

  // Dark with bright glints, so its shape shows in light and shade and not only in red.
  void blood() {
    fill([](float nx, float ny, float nz, float *rgb) {
      const float up = -ny * 0.85f - nx * 0.35f;
      const float light = 0.34f + 0.40f * smooth(-0.3f, 0.8f, up);
      const float rim = 0.45f + 0.55f * smooth(0.10f, 0.45f, nz);
      const float spot = glint(nx, ny, nz, -0.42f, -0.55f, 46) + 0.30f * glint(nx, ny, nz, 0.45f, 0.35f, 18);
      rgb[0] = light * rim * 1.25f + spot;
      rgb[1] = light * rim * 0.10f + spot * 0.86f;
      rgb[2] = light * rim * 0.12f + spot * 0.82f;
    });
  }

 protected:
  static float smooth(float from, float to, float v) {
    const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
  }
  static float glint(float nx, float ny, float nz, float lx, float ly, float hardness) {
    const float lz = sqrtf(1 - lx * lx - ly * ly);
    return powf(std::max(0.0f, nx * lx + ny * ly + nz * lz), hardness);
  }
  template<typename F> void fill(F &&shade) {
    for (int j = 0; j < SIZE; j++) {
      for (int i = 0; i < SIZE; i++) {
        float nx = (i + 0.5f) / (SIZE / 2) - 1, ny = (j + 0.5f) / (SIZE / 2) - 1;
        const float r2 = nx * nx + ny * ny;
        if (r2 > 0.98f) {
          const float shrink = sqrtf(0.98f / r2);
          nx *= shrink;
          ny *= shrink;
        }
        float rgb[3];
        shade(nx, ny, sqrtf(std::max(0.0f, 1 - nx * nx - ny * ny)), rgb);
        colors[j * SIZE + i] = pack(rgb[0], rgb[1], rgb[2]);
      }
    }
  }
};

// Draws the surface one 4 pixel tall band at a time.
class Painter {
 public:
  static constexpr int BAND = Surface::CELL;
  static constexpr int BANDS = (SCREEN + BAND - 1) / BAND;

  // Reflections slide as the dish tilts, since the room stays where it is.
  // Call it before each frame.
  void look_from(float tilt_x, float tilt_y) {
    done_band_ = -2;
    shift_x_ = std::clamp(tilt_x, -1.0f, 1.0f) * 0.22f;
    shift_y_ = std::clamp(tilt_y, -1.0f, 1.0f) * 0.22f;
  }

  // Which pixels of a band can be wet.
  static Surface::Extent wet_pixels(const Surface &surface, int band) {
    Surface::Extent both = surface.wet[band + 1];
    both.include(surface.wet[band + 2].from, surface.wet[band + 2].to);
    if (both.to < 0)
      return {};
    Surface::Extent pixels;
    pixels.include(std::max(0, (both.from - 2) * BAND), std::min(SCREEN, both.to * BAND));
    return pixels;
  }

  // The visible part of a band, given the round screen.
  static void span(int band, int *left, int *width) {
    const float top = fabsf(band * BAND - CENTER), bottom = fabsf(band * BAND + BAND - CENTER);
    const float y = std::min(top, bottom);
    const float half = sqrtf(std::max(0.0f, CENTER * CENTER - y * y));
    *left = std::max(0, (int) ((CENTER - half) / BAND)) * BAND;
    *width = SCREEN - 2 * *left;
  }

  // Fills `pixels`, which is `width` wide and up to BAND rows tall.
  void paint(const Surface &surface, const Shine &shine, int band, int left, int width, uint16_t *pixels) {
    const int rows = std::min(BAND, SCREEN - band * BAND);
    const int from = left / BAND, to = (left + width + BAND - 1) / BAND;
    // The bottom edge of one band is the top edge of the next.
    if (band == done_band_ + 1 && from == done_from_ && to == done_to_)
      std::swap(upper_, lower_);
    else
      slopes(surface, band + 1, from, to, upper_);
    slopes(surface, band + 2, from, to, lower_);
    done_band_ = band;
    done_from_ = from;
    done_to_ = to;
    for (int i = from; i <= to; i++) {
      down_[i].mass = (lower_[i].mass - upper_[i].mass) >> 2;
      down_[i].slope = (lower_[i].slope - upper_[i].slope) >> 2;
      along_[i] = upper_[i];
    }
    for (int row = 0; row < rows; row++) {
      uint16_t *out = pixels + row * width, *const end = out + width;
      Point here = along_[from];
      for (int i = from; i < to; i++) {
        const Point next = along_[i + 1];
        along_[i] = {here.mass + down_[i].mass, here.slope + down_[i].slope};
        const int slope_step = (next.slope - here.slope) >> 2;
        int slope = here.slope;
        if (here.mass >= EDGE + SOFT && next.mass >= EDGE + SOFT && end - out >= BAND) {
          for (int n = 0; n < BAND; n++) {
            *out++ = color(shine, slope);
            slope += slope_step;
          }
        } else if (here.mass <= EDGE && next.mass <= EDGE && end - out >= BAND) {
          for (int n = 0; n < BAND; n++)
            *out++ = 0;
        } else {
          const int count = std::min<int>(BAND, end - out);
          const int mass_step = (next.mass - here.mass) >> 2;
          int mass = here.mass;
          for (int n = 0; n < count; n++) {
            *out++ = mass <= EDGE ? 0 : mass >= EDGE + SOFT ? color(shine, slope) : fade(color(shine, slope), mass - EDGE);
            mass += mass_step;
            slope += slope_step;
          }
        }
        here = next;
      }
      along_[to] = {here.mass + down_[to].mass, here.slope + down_[to].slope};
    }
  }

 protected:
  // Mass as Surface has it, and both slopes in one number so that one addition moves both: y in the top half and x in
  // the bottom, from 0 to 32767. The low 4 bits of y are 0, so dividing by 4 twice leaves nothing to spill into x.
  struct Point {
    int mass, slope;
  };
  static uint16_t color(const Shine &shine, uint32_t slope) {
    constexpr int DROP = 15 - Shine::BITS, MASK = Shine::SIZE - 1;
    return shine.colors[(slope >> (16 + DROP)) << Shine::BITS | (slope >> DROP & MASK)];
  }
  static constexpr int EDGE = Surface::MASS / 2, SOFT = Surface::MASS / 4;

  Point rows_[2][Surface::GRID];
  Point down_[Surface::GRID], along_[Surface::GRID];
  Point *upper_ = rows_[0], *lower_ = rows_[1];
  int done_band_ = -2, done_from_ = 0, done_to_ = 0;
  float shift_x_ = 0, shift_y_ = 0;

  static uint16_t fade(uint16_t color, int amount) {
    const int part = amount * 32 / SOFT;
    const uint32_t c = (uint16_t) (color >> 8 | color << 8);
    const uint32_t dim = ((c & 0xF81F) * part >> 5 & 0xF81F) | ((c & 0x07E0) * part >> 5 & 0x07E0);
    return dim >> 8 | dim << 8;
  }

  void slopes(const Surface &surface, int row, int from, int to, Point *out) {
    row = std::clamp(row, 1, Surface::GRID - 2);
    const uint16_t *h = &surface.height[row * Surface::GRID], *m = &surface.mass[row * Surface::GRID];
    // Seen from close up, the far side of a flat pool mirrors a different part of the room than the near side.
    const float tilt_x = shift_x_ - 0.30f, tilt_y = shift_y_ + (row * (1.0f / Surface::GRID) - 0.5f) * 0.6f;
    for (int i = from; i <= to; i++) {
      const int at = std::clamp(i + 1, 1, Surface::GRID - 2);
      const int mass = m[at];
      if (mass <= 0) {
        out[i] = {mass, 16384 << 16 | 16384};
        continue;
      }
      float x = (h[at - 1] - h[at + 1]) * STEEP, y = (h[at - Surface::GRID] - h[at + Surface::GRID]) * STEEP;
      const float scale = inverse_sqrt(1.0f + x * x + y * y);
      x = std::clamp(x * scale + tilt_x + at * (0.6f / Surface::GRID), -0.999f, 0.999f);
      y = std::clamp(y * scale + tilt_y, -0.999f, 0.999f);
      out[i] = {mass, ((int) ((y + 1) * 16383) & ~15) << 16 | (int) ((x + 1) * 16383)};
    }
  }
  static constexpr float STEEP = 2.2f / Surface::HEIGHT;
};

// Turns microphone samples into a loudness from 0 to 1. It learns how loud the room is, so the microphone's gain
// doesn't matter. hear() runs on the microphone's own task.
class Ear {
 public:
  void hear(const int16_t *samples, size_t count) {
    if (count == 0)
      return;
    float sum = 0, squares = 0;
    for (size_t i = 0; i < count; i++) {
      const float s = samples[i];
      sum += s;
      squares += s * s;
    }
    const float mean = sum / count;
    const float power = squares / count - mean * mean;
    if (power < 0.5f || warm_up_ > 0) {  // the microphone starts with silence, then a thump
      warm_up_ = power < 0.5f ? warm_up_ : warm_up_ - 1;
      return;
    }
    const float level = 10.0f * log10f(power);  // dB over one step
    level_ = level;
    if (room_ < -100)
      room_ = level;
    room_ += (level - room_) * (level < room_ ? 0.05f : 0.003f);
    loudness_ = std::clamp((level - room_ - 11.0f) / 26.0f, 0.0f, 1.0f);
  }
  float loudness() const { return loudness_; }
  float level() const { return level_; }
  float room() const { return room_; }

 protected:
  int warm_up_ = 30;
  std::atomic<float> loudness_{0}, level_{0}, room_{-1000};
};

}  // namespace fluid
