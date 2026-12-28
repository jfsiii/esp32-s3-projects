// Checks the liquid itself, with no board or screen. In liquid/:
// clang++ -std=c++20 -O2 test/test_fluid.cpp -o /tmp/t && /tmp/t
// For the Blood one, after blood/build.py, add: -DFLUID_IN_BLOOD -Iblood/build blood/build/libliquid-mac.a
#ifdef FLUID_IN_BLOOD
#include "../fluid_blood.h"
#else
#include "../fluid.h"
#endif

#include <cstdio>
#include <vector>

using namespace fluid;

static int failures = 0;
static void check(const char *name, bool passed) {
  printf("%s %s\n", passed ? "ok  " : "FAIL", name);
  failures += !passed;
}

struct Summary {
  float x = 0, y = 0, speed = 0, spread = 0, turning = 0, farthest = 0;
  bool finite = true;
};
static Summary look(const Dish &dish) {
  Summary s;
  for (const Particle &p : dish.particles) {
    s.x += p.x / COUNT;
    s.y += p.y / COUNT;
    s.speed += hypotf(p.vx, p.vy) / COUNT;
    s.farthest = std::max(s.farthest, hypotf(p.x - CENTER, p.y - CENTER));
    s.turning += ((p.x - CENTER) * p.vy - (p.y - CENTER) * p.vx) / COUNT;
    s.finite = s.finite && std::isfinite(p.x + p.y + p.vx + p.vy);
  }
  for (const Particle &p : dish.particles)
    s.spread += hypotf(p.x - s.x, p.y - s.y) / COUNT;
  return s;
}
static Summary run(Dish &dish, const World &world, int steps) {
  for (int i = 0; i < steps; i++)
    dish.step(world);
  return look(dish);
}
// Which liquid and which gravity the checks below are run with. The C++ liquid has only the first of each.
static uint32_t liquid_now = 0, pull_now = 0;
static World still() {
  World world;
  world.liquid = liquid_now;
  world.pull = pull_now;
  return world;
}
static World tilted(float x, float y) {
  World world = still();
  world.tilt_x = x;
  world.tilt_y = y;
  return world;
}

// How it answers to tilt, touch, sound and turning. Leaves `dish` as a pool at the bottom.
static void behaves(Dish &dish) {
  dish = Dish();
  dish.pour();
  Summary flat = run(dish, still(), 600);
  check("lying flat, it stays near the middle", hypotf(flat.x - CENTER, flat.y - CENTER) < 90);
  check("and keeps moving gently", flat.speed > 0.1f && flat.speed < 2.5f);

  bool follows = true, inside = true;
  for (auto [x, y] : {std::pair{0.f, 1.f}, {1.f, 0.f}, {0.f, -1.f}, {-1.f, 0.f}}) {
    Summary s = run(dish, tilted(x, y), 240);
    follows = follows && (s.x - CENTER) * x + (s.y - CENTER) * y > 90;
    inside = inside && s.farthest <= DISH + 0.1f;
  }
  check("it runs downhill, whichever way that is", follows);
  check("and never leaves the dish", inside);
  Summary pool = run(dish, tilted(0, 1), 400);
  check("a pool settles", pool.speed < 0.4f);

  static Dish poked;
  poked = dish;
  World finger = tilted(0, 1);
  finger.touched = true;
  finger.finger_x = CENTER;
  finger.finger_y = 330;
  const float tapped = run(poked, finger, 4).speed;
  check("a tap splashes", tapped > 3 * pool.speed);

  static Dish stirred;
  stirred = Dish();
  stirred.pour();
  World stir = still();
  stir.touched = true;
  stir.finger_y = CENTER;
  stir.finger_x = 120;
  run(stirred, stir, 30);
  float before = look(stirred).x;
  for (int i = 0; i < 25; i++) {
    stir.finger_x += 8;
    stirred.step(stir);
  }
  check("a drag pulls it along", look(stirred).x > before + 8);

  static Dish shouted;
  shouted = dish;
  World loud = tilted(0, 1);
  loud.loudness = 0.9f;
  Summary crown = run(shouted, loud, 60);
  if (pull_now == 0)
    check("a shout throws it up", crown.y < pool.y - 20 && crown.spread > pool.spread * 1.15f);
  else  // the liquids that came later only shiver, as a real one would
    check("a shout makes it shiver where it is", crown.speed > pool.speed + 0.1f && fabsf(crown.y - pool.y) < 15 &&
                                                   crown.spread < pool.spread * 1.1f);
  check("and silence lets it settle", run(shouted, tilted(0, 1), 700).speed < 0.4f);

  static Dish spun;
  spun = Dish();
  spun.pour();
  run(spun, still(), 60);
  before = look(spun).turning;
  World turn = still();
  turn.spin = 6;
  const float turned = run(spun, turn, 1).turning;
  if (pull_now == 0) {
    check("turning the dish clockwise leaves the liquid behind", turned < before - 20);
  } else {
    // It stays behind by coming round a circle, as far from the middle as it was, and is not thrown outward.
    static Dish carried;
    carried = dish;
    World round = tilted(0, 1);
    round.spin = 6;
    const Summary start = look(carried), moved = run(carried, round, 1);
    const float far = hypotf(start.x - CENTER, start.y - CENTER), still_far = hypotf(moved.x - CENTER, moved.y - CENTER);
    check("turning the dish clockwise carries the liquid round", moved.x > start.x + 4 && fabsf(still_far - far) < 2);
  }
  printf("     flat speed %.2f, pool speed %.2f, tap speed %.2f, shout lifts %.0f px, turning %.0f\n", flat.speed,
         pool.speed, tapped, pool.y - crown.y, turned - before);
}

int main() {
  static Dish dish;
  behaves(dish);
#ifdef FLUID_IN_BLOOD
  // The board starts at pull 2, and the button gives the rest.
  for (pull_now = 1; pull_now < 4; pull_now++)
    for (liquid_now = 0; liquid_now < 2; liquid_now++) {
      static Dish other;
      printf("pull %u, %s:\n", (unsigned) pull_now, liquid_now ? "blood" : "mercury");
      behaves(other);
    }
  liquid_now = pull_now = 0;
#endif

  static Dish confused = dish;
  World nonsense = tilted(NAN, INFINITY);
  nonsense.spin = nonsense.loudness = NAN;
  check("bad sensor readings are ignored", run(confused, nonsense, 5).finite);
  World rough = tilted(4, -4);
  rough.loudness = 1;
  rough.touched = true;
  bool survives = true;
  for (int i = 0; i < 900; i++) {
    rough.tilt_x = 4 * sinf(i * 0.7f);
    rough.spin = 15 * sinf(i * 0.5f);
    rough.touched = i % 3 != 0;
    rough.finger_x = 466 * (0.5f + 0.5f * sinf(i * 1.3f));
    rough.finger_y = 466 * (0.5f + 0.5f * sinf(i * 0.9f));
    confused.step(rough);
    Summary s = look(confused);
    survives = survives && s.finite && s.farthest <= DISH + 0.1f;
  }
  check("rough handling doesn't break it", survives);

#ifdef FLUID_IN_BLOOD
  // Every way gravity can feel, with both liquids. The rows are the most frames to cross the dish at 1 g.
  static const int most_frames[4] = {75, 30, 26, 22};
  bool all_cross = true, all_settle = true, all_survive = true, thick_is_slower = true;
  for (uint32_t pull = 0; pull < 4; pull++) {
    int crossed[2] = {};
    for (uint32_t liquid = 0; liquid < 2; liquid++) {
      static Dish other;
      other = Dish();
      other.pour();
      World down = tilted(0, 1), up = tilted(0, -1);
      down.pull = up.pull = pull;
      down.liquid = up.liquid = liquid;
      run(other, up, 400);
      const float top = look(other).y;
      const float bottom = 2 * CENTER - top;
      int frames = 0;
      while (frames < 400 && look(other).y < top + 0.9f * (bottom - top)) {
        other.step(down);
        frames++;
      }
      crossed[liquid] = frames;
      all_cross = all_cross && frames <= most_frames[pull] * (liquid == 1 && pull > 0 ? 1.4f : 1.0f);
      all_settle = all_settle && run(other, down, 600).speed < 0.4f;
      World wild = rough;
      wild.pull = pull;
      wild.liquid = liquid;
      for (int i = 0; i < 900; i++) {
        wild.tilt_x = 4 * sinf(i * 0.7f);
        wild.spin = 15 * sinf(i * 0.5f);
        wild.touched = i % 3 != 0;
        wild.finger_x = 466 * (0.5f + 0.5f * sinf(i * 1.3f));
        wild.finger_y = 466 * (0.5f + 0.5f * sinf(i * 0.9f));
        other.step(wild);
        Summary s = look(other);
        all_survive = all_survive && s.finite && s.farthest <= DISH + 0.1f;
      }
    }
    printf("     pull %u: mercury crosses in %d frames, blood in %d\n", (unsigned) pull, crossed[0], crossed[1]);
    thick_is_slower = thick_is_slower && (pull == 0 ? crossed[1] == crossed[0] : crossed[1] > crossed[0]);
  }
  check("each pull crosses the dish in time", all_cross);
  check("and its pool settles", all_settle);
  check("and it survives rough handling", all_survive);
  check("blood is slower than mercury, except as it first was", thick_is_slower);
#endif

  // Painting only the wet part has to give the same picture as painting everything.
  static Surface surface;
  static Shine shine;
  static Painter partly, fully;
  static Spot spots[COUNT];
  static uint16_t some[SCREEN * Painter::BAND], all[SCREEN * Painter::BAND];
  shine.mercury();
  static Dish shouted;
  shouted = dish;
  World loud = tilted(0, 1);
  loud.loudness = 0.9f;
  run(shouted, loud, 60);
  run(shouted, tilted(0, 1), 700);
  bool same = true;
  long painted = 0, wet_pixels = 0;
  for (int frame = 0; frame < 60; frame++) {
    run(shouted, frame < 30 ? loud : tilted(1, 0), 2);
    shouted.copy_spots(spots);
    surface.lay(spots);
    surface.smooth(3);
    partly.look_from(0, 0);
    fully.look_from(0, 0);
    for (int band = 0; band < Painter::BANDS; band++) {
      const auto wet = Painter::wet_pixels(surface, band);
      const int rows = std::min(Painter::BAND, SCREEN - band * Painter::BAND);
      fully.paint(surface, shine, band, 0, SCREEN, all);
      const int width = std::max(0, wet.to - wet.from);
      if (width)
        partly.paint(surface, shine, band, wet.from, width, some);
      painted += width * rows;
      for (int row = 0; row < rows; row++) {
        for (int x = 0; x < SCREEN; x++) {
          const bool in = width && x >= wet.from && x < wet.to;
          const uint16_t pixel = all[row * SCREEN + x];
          same = same && pixel == (in ? some[row * width + x - wet.from] : 0);
          wet_pixels += pixel != 0;
        }
      }
    }
  }
  check("painting only the wet part misses nothing", same && wet_pixels > 0 && painted < 60L * SCREEN * SCREEN * 9 / 10);

  bool quiet = true, hears = true;
  for (float gain : {30.0f, 1000.0f}) {
    Ear ear;
    std::vector<int16_t> sound(512);
    const auto play = [&](float volume, int times) {
      for (int t = 0; t < times; t++) {
        for (size_t i = 0; i < sound.size(); i++)
          sound[i] = (int16_t) (200 + volume * sinf(i * 1.7f + t));
        ear.hear(sound.data(), sound.size());
      }
      return ear.loudness();
    };
    quiet = quiet && play(0, 50) == 0 && play(gain, 100) == 0;
    hears = hears && play(gain * 20, 2) > 0.4f;
    quiet = quiet && play(gain, 30) == 0;
  }
  check("a steady room is silence, whatever the gain", quiet);
  check("something louder than the room is heard", hears);

  puts(failures ? "failed" : "all passed");
  return failures != 0;
}
