// Gives the C++ liquid and the Blood one the same input and compares what comes out. In liquid/, after
// blood/build.py:
// clang++ -std=c++20 -O2 -Iblood/build test/compare_fluid.cpp blood/build/libliquid-mac.a -o /tmp/t && /tmp/t
#define fluid in_cpp
#include "../fluid.h"
#undef fluid
#include "../fluid_blood.h"

#include <cstdio>
#include <vector>
namespace in_blood = fluid;

static int failures = 0;
static void check(const char *name, double worst, double allowed) {
  const bool passed = worst <= allowed;
  printf("%s %s: worst difference %g, allowed %g\n", passed ? "ok  " : "FAIL", name, worst, allowed);
  failures += !passed;
}

// The farthest apart any of the three colors are, from 0 to 1.
static double apart(uint16_t a, uint16_t b) {
  a = a >> 8 | a << 8;
  b = b >> 8 | b << 8;
  return std::max({abs((a >> 11) - (b >> 11)) / 31.0, abs((a >> 5 & 63) - (b >> 5 & 63)) / 63.0,
                   abs((a & 31) - (b & 31)) / 31.0});
}

int main() {
  static in_cpp::Dish cpp;
  static in_blood::Dish blood;
  static in_cpp::Surface cpp_surface;
  static in_blood::Surface blood_surface;
  static in_cpp::Painter cpp_painter;
  static in_blood::Painter blood_painter;
  static in_cpp::Shine cpp_shine;
  static in_blood::Shine blood_shine;
  static in_cpp::Spot cpp_spots[in_cpp::COUNT];
  static in_blood::Spot blood_spots[in_blood::COUNT];
  static_assert(in_cpp::COUNT == in_blood::COUNT && sizeof(cpp.particles) == sizeof(blood.particles));

  double colors = 0;
  cpp_shine.blood();
  blood_shine.blood();
  for (size_t i = 0; i < std::size(cpp_shine.colors); i++)
    colors = std::max(colors, apart(cpp_shine.colors[i], blood_shine.colors[i]));
  cpp_shine.mercury();
  blood_shine.mercury();
  for (size_t i = 0; i < std::size(cpp_shine.colors); i++)
    colors = std::max(colors, apart(cpp_shine.colors[i], blood_shine.colors[i]));
  check("colors", colors, 1.01 / 31);

  cpp.pour();
  blood.pour();
  double places = 0, speeds = 0, mass = 0, height = 0, pixels = 0, extents = 0;
  long wet = 0, off = 0;
  for (int step = 0; step < 3000; step++) {
    // Tilts all around, shouts, twists, drags and taps, with quiet stretches.
    const float t = step / 60.0f;
    const float tilt_x = step < 300 ? 0 : sinf(t * 0.9f), tilt_y = step < 300 ? 0 : cosf(t * 0.7f);
    const float spin = step % 500 > 400 ? 6 * sinf(t * 9) : 0, loudness = step % 700 > 600 ? 0.8f : 0;
    const float x = 233 + 150 * sinf(t * 2.1f), y = 233 + 150 * cosf(t * 1.7f);
    const bool touched = step % 160 > 90 || step % 37 == 0;
    // Small differences grow with time in any fluid, so each step starts from the same place.
    memcpy(blood.particles, cpp.particles, sizeof(blood.particles));
    cpp.step({tilt_x, tilt_y, spin, x, y, touched, loudness});
    blood.step({tilt_x, tilt_y, spin, x, y, touched, loudness});
    for (int i = 0; i < in_cpp::COUNT; i++) {
      const auto &a = cpp.particles[i];
      const auto &b = blood.particles[i];
      places = std::max<double>({places, fabsf(a.x - b.x), fabsf(a.y - b.y)});
      speeds = std::max<double>({speeds, fabsf(a.vx - b.vx), fabsf(a.vy - b.vy)});
    }
    if (step % 5)
      continue;
    cpp.copy_spots(cpp_spots);
    memcpy(blood_spots, cpp_spots, sizeof(blood_spots));
    cpp_surface.lay(cpp_spots);
    blood_surface.lay(blood_spots);
    cpp_surface.smooth(3);
    blood_surface.smooth(3);
    for (int i = 0; i < in_cpp::Surface::GRID * in_cpp::Surface::GRID; i++) {
      mass = std::max<double>(mass, abs(cpp_surface.mass[i] - blood_surface.mass[i]));
      height = std::max<double>(height, abs(cpp_surface.height[i] - blood_surface.height[i]));
    }
    cpp_painter.look_from(tilt_x, tilt_y);
    blood_painter.look_from(tilt_x, tilt_y);
    for (int band = 0; band < in_cpp::Painter::BANDS; band++) {
      const auto a = in_cpp::Painter::wet_pixels(cpp_surface, band);
      const auto b = in_blood::Painter::wet_pixels(blood_surface, band);
      int left, width, blood_left, blood_width;
      in_cpp::Painter::span(band, &left, &width);
      in_blood::Painter::span(band, &blood_left, &blood_width);
      extents = std::max<double>({extents, (double) abs(a.from - b.from), (double) abs(a.to - b.to),
                                  (double) abs(left - blood_left), (double) abs(width - blood_width)});
      static uint16_t one[in_cpp::SCREEN * 4], other[in_cpp::SCREEN * 4];
      cpp_painter.paint(cpp_surface, cpp_shine, band, left, width, one);
      blood_painter.paint(blood_surface, blood_shine, band, left, width, other);
      const int count = width * std::min(4, in_cpp::SCREEN - band * 4);
      for (int i = 0; i < count; i++) {
        wet += one[i] != 0;
        off += one[i] != other[i];
        pixels = std::max(pixels, apart(one[i], other[i]));
      }
    }
  }
  check("where particles are after a step", places, 0.001);
  check("how fast they go", speeds, 0.001);
  check("mass on the grid", mass, 0);
  check("height of the surface", height, 0);
  check("which pixels are wet or visible", extents, 0);
  printf("     %.3f%% of %ld wet pixels differ, by at most %.0f%%\n", 100.0 * off / wet, wet, 100 * pixels);
  check("share of pixels that differ", (double) off / wet, 0.005);

  in_cpp::Ear cpp_ear;
  in_blood::Ear blood_ear;
  double heard = 0, loudest = 0;
  std::vector<int16_t> sound(512);
  for (int t = 0; t < 400; t++) {
    const float volume = t % 90 > 70 ? 9000 : t % 40 == 0 ? 0 : 200 + 100 * sinf(t);
    for (size_t i = 0; i < sound.size(); i++)
      sound[i] = 150 + volume * sinf(i * 1.7f + t);
    cpp_ear.hear(sound.data(), sound.size());
    blood_ear.hear(sound.data(), sound.size());
    heard = std::max<double>({heard, fabsf(cpp_ear.loudness() - blood_ear.loudness()),
                              fabsf(cpp_ear.level() - blood_ear.level()) / 100});
    loudest = std::max<double>(loudest, cpp_ear.loudness());
  }
  check("loudness", heard, 0.001);
  if (wet == 0 || loudest < 0.4) {
    puts("FAIL the input never made a picture or a noise");
    failures++;
  }
  puts(failures ? "failed" : "all passed");
  return failures != 0;
}
