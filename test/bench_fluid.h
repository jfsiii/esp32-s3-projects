#pragma once
// Times each stage of the C++ liquid and the Blood one on the board, on one core and with the same input.
// Only fluid_bench.yaml includes it.
#define fluid in_cpp
#include "fluid.h"
#undef fluid
#include "fluid_blood.h"

#include <cstdio>
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <new>

namespace bench {

template<typename T> T *make() { return new (heap_caps_malloc(sizeof(T), MALLOC_CAP_INTERNAL)) T(); }

struct Cycles {
  const char *name;
  uint64_t total = 0;
  uint32_t times = 0;
  template<typename F> void time(F &&work) {
    const uint32_t start = esp_cpu_get_cycle_count();
    work();
    total += esp_cpu_get_cycle_count() - start;
    times++;
  }
};

template<typename Dish, typename World, typename Surface, typename Shine, typename Painter, typename Spot>
void run(const char *version, uint32_t pull = 0) {
  auto *dish = make<Dish>();
  auto *surface = make<Surface>();
  auto *shine = make<Shine>();
  auto *painter = make<Painter>();
  auto *spots = (Spot *) heap_caps_malloc(sizeof(Spot) * 512, MALLOC_CAP_INTERNAL);
  constexpr int PIXELS = 466 * 4;
  auto *pixels = (uint16_t *) heap_caps_calloc(PIXELS, 2, MALLOC_CAP_INTERNAL);
  for (const char *scene : {"flat", "upright", "shout"}) {
    World world;
    world.tilt_y = scene[0] == 'f' ? 0 : 1;
    world.loudness = scene[0] == 's' ? 1 : 0;
    world.pull = pull;
    dish->pour();
    Cycles color{"color"}, step{"step"}, lay{"lay"}, smooth{"smooth"}, paint{"paint"};
    color.time([&] { shine->mercury(); });
    for (int i = 0; i < 120; i++) {
      dish->step(world);
      if (i % 20 == 0)
        vTaskDelay(1);
    }
    uint32_t sum = 0;
    for (int frame = 0; frame < 30; frame++) {
      step.time([&] { dish->step(world); });
      dish->copy_spots(spots);
      lay.time([&] { surface->lay(spots); });
      smooth.time([&] { surface->smooth(3); });
      painter->look_from(world.tilt_x, world.tilt_y);
      paint.time([&] {
        for (int band = 0; band < Painter::BANDS; band++) {
          const auto wet = Painter::wet_pixels(*surface, band);
          if (wet.to > wet.from)
            painter->paint(*surface, *shine, band, wet.from, wet.to - wet.from, pixels);
        }
      });
      for (int i = 0; i < PIXELS; i++)
        sum = sum * 31 + pixels[i];
      vTaskDelay(1);
    }
    printf("BENCH %-6s %-8s", version, scene);
    for (const Cycles &c : {step, lay, smooth, paint, color})
      printf(" %s %.2f", c.name, c.total / 240000.0f / c.times);
    printf(" ms  sum %08lx  x %.1f y %.1f\n", (unsigned long) sum, dish->particles[7].x, dish->particles[7].y);
  }
  for (void *p : {(void *) dish, (void *) surface, (void *) shine, (void *) painter, (void *) spots, (void *) pixels})
    heap_caps_free(p);
}

inline void start() {
  const auto all = [](void *) {
    vTaskDelay(pdMS_TO_TICKS(1500));
    for (int round = 0; round < 2; round++) {
      run<in_cpp::Dish, in_cpp::World, in_cpp::Surface, in_cpp::Shine, in_cpp::Painter, in_cpp::Spot>("C++");
      run<fluid::Dish, fluid::World, fluid::Surface, fluid::Shine, fluid::Painter, fluid::Spot>("Blood");
    }
    for (uint32_t pull = 1; pull <= 3; pull++) {
      static const char *const names[] = {"", "pull-1", "pull-2", "pull-3"};
      run<fluid::Dish, fluid::World, fluid::Surface, fluid::Shine, fluid::Painter, fluid::Spot>(names[pull], pull);
    }
    printf("BENCH stack left %d bytes\nBENCH done\n", (int) uxTaskGetStackHighWaterMark(nullptr));
    vTaskDelete(nullptr);
  };
  xTaskCreatePinnedToCore(all, "bench", 8192, nullptr, 5, nullptr, 1);
}

}  // namespace bench
