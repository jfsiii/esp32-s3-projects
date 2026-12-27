// Checks liquid/to_c.py: Blood's own build for the Mac and the C translation of the same code must give the same bits.
// test/compare_to_c.sh builds and runs it.
#include <cmath>
#include <cstdio>
#include <cstring>

#include "liquid.h"

// The translation, with its functions renamed by compare_to_c.sh.
#define TRANSLATED(name) decltype(liquid_##name) in_c_##name;
extern "C" {
TRANSLATED(blood) TRANSLATED(dry) TRANSLATED(hear) TRANSLATED(lay) TRANSLATED(listen) TRANSLATED(look_from)
TRANSLATED(mercury) TRANSLATED(paint) TRANSLATED(pour) TRANSLATED(smooth) TRANSLATED(span) TRANSLATED(splash)
TRANSLATED(spots) TRANSLATED(step) TRANSLATED(wet_pixels)
}

static int failures = 0;
template<typename T> static void same(const char *what, int step, const T &a, const T &b) {
  if (memcmp(&a, &b, sizeof(T)) && failures++ < 10)
    printf("FAIL %s differs at step %d\n", what, step);
}

template<typename T> struct Pair {
  T blood{}, c{};
};

int main() {
  static Pair<liquid_Dish> dish;
  static Pair<liquid_Surface> surface;
  static Pair<liquid_Painter> painter;
  static Pair<liquid_Shine> shine;
  static Pair<liquid_Ear> ear;
  static Pair<liquid_Spot[512]> spots;
  static Pair<uint16_t[466 * 4]> pixels;

  liquid_blood(&shine.blood), in_c_blood(&shine.c);
  same("blood's colors", 0, shine.blood, shine.c);
  liquid_mercury(&shine.blood), in_c_mercury(&shine.c);
  same("mercury's colors", 0, shine.blood, shine.c);
  liquid_pour(&dish.blood), in_c_pour(&dish.c);
  liquid_dry(&surface.blood), in_c_dry(&surface.c);
  liquid_listen(&ear.blood), in_c_listen(&ear.c);

  long painted = 0;
  for (int step = 0; step < 2000; step++) {
    const float t = step / 60.0f;
    const float x = 233 + 150 * sinf(t * 2.1f), y = 233 + 150 * cosf(t * 1.7f);
    const liquid_World world{step < 300 ? 0 : sinf(t * 0.9f), step < 300 ? 0 : cosf(t * 0.7f),
                             step % 500 > 400 ? 6.0f : 0, x, y, step % 300 > 200, step % 700 > 600 ? 0.8f : 0,
                             (uint32_t) step / 250 % 2, (uint32_t) step / 500 % 4};  // every pull with both liquids
    liquid_step(&dish.blood, &world), in_c_step(&dish.c, &world);
    if (step % 97 == 0)
      liquid_splash(&dish.blood, x, y, 6), in_c_splash(&dish.c, x, y, 6);
    same("the dish", step, dish.blood, dish.c);

    int16_t samples[160];
    for (int i = 0; i < 160; i++)
      samples[i] = (int16_t) ((step % 90) * 300 * sinf(i * 0.3f));
    liquid_hear(&ear.blood, samples, 160), in_c_hear(&ear.c, samples, 160);
    same("the ear", step, ear.blood, ear.c);

    if (step % 4)
      continue;
    liquid_spots(&dish.blood, spots.blood, 512), in_c_spots(&dish.c, spots.c, 512);
    liquid_lay(&surface.blood, spots.blood, 512), in_c_lay(&surface.c, spots.c, 512);
    liquid_smooth(&surface.blood, 3), in_c_smooth(&surface.c, 3);
    same("the surface", step, surface.blood, surface.c);
    liquid_look_from(&painter.blood, world.tilt_x, world.tilt_y), in_c_look_from(&painter.c, world.tilt_x, world.tilt_y);
    for (int band = 0; band < 117; band++) {
      liquid_Extent wet{}, wet_c{};
      liquid_wet_pixels(&surface.blood, band, &wet), in_c_wet_pixels(&surface.c, band, &wet_c);
      same("what is wet", step, wet, wet_c);
      int32_t left, width, left_c, width_c;
      liquid_span(band, &left, &width), in_c_span(band, &left_c, &width_c);
      if (left != left_c || width != width_c)
        printf("FAIL the span of band %d differs\n", band), failures++;
      if (step % 8)  // sometimes only what is wet, as on the board
        left = wet.from, width = wet.to - wet.from;
      const int size = width * (band == 116 ? 2 : 4);
      if (width <= 0)
        continue;
      liquid_paint(&painter.blood, &surface.blood, &shine.blood, band, left, width, pixels.blood, size);
      in_c_paint(&painter.c, &surface.c, &shine.c, band, left, width, pixels.c, size);
      same("the picture", step, pixels.blood, pixels.c);
      painted += size;
    }
  }
  printf("%ld pixels painted by both\n%s\n", painted, failures ? "FAILED" : "all passed");
  return failures > 0;
}
