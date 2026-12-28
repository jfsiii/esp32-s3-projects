#pragma once
// Finds out where the time goes: every millisecond, on both cores, it notes which instruction was interrupted.
// Only fluid_profile.yaml includes it. test/profile_fluid.py turns the addresses into source lines.
#include <algorithm>
#include <esp_attr.h>
#include <esp_freertos_hooks.h>
#include <esp_heap_caps.h>
#include <esp_private/cache_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <xtensa_context.h>
#include "fluid_app.h"

namespace profile {

struct Scene {
  const char *name;
  fluid::World world;
};
inline const Scene SCENES[] = {
    {"flat", {}},
    {"upright", {.tilt_y = 1}},
    {"shout", {.tilt_y = 1, .loudness = 1}},
};
constexpr int SCENE_MS = 8000, SETTLE_MS = 1500, MOST = SCENE_MS;

inline uint32_t *samples[2];
inline volatile int counts[2];
inline volatile bool sampling = false;

// The compiler can't put inline functions or templates in fast memory, hence "static".
static void IRAM_ATTR tick() {
  const int core = xPortGetCoreID();
  if (!sampling || counts[core] >= MOST || !spi_flash_cache_enabled())
    return;
  // The interrupt saved the task's registers on its stack, and the first field of a task says where.
  const auto *task = (const XtExcFrame *const *) xTaskGetCurrentTaskHandleForCore(core);
  const int at = counts[core];
  samples[core][at] = (uint32_t) (*task)->pc;
  counts[core] = at + 1;
}

inline void dump(const char *scene) {
  for (int core = 0; core < 2; core++) {
    uint32_t *from = samples[core], *to = from + counts[core];
    std::sort(from, to);
    printf("PROFILE %s core%d total %d\n", scene, core, (int) (to - from));
    while (from < to) {
      uint32_t *next = std::upper_bound(from, to, *from);
      printf("PC %s %d %08lx %d\n", scene, core, (unsigned long) *from, (int) (next - from));
      from = next;
      fflush(stdout);
      vTaskDelay(1);  // the USB port only takes so much at once
    }
  }
}

// Plays the scenes to the liquid, then prints what it found.
inline void run() {
  for (auto &buffer : samples)
    buffer = (uint32_t *) heap_caps_malloc(MOST * 4, MALLOC_CAP_SPIRAM);
  esp_register_freertos_tick_hook_for_cpu(tick, 0);
  esp_register_freertos_tick_hook_for_cpu(tick, 1);
  const auto play = [](void *) {
    vTaskDelay(pdMS_TO_TICKS(8000));  // Wi-Fi is up by then
    for (const Scene &scene : SCENES) {
      app_fluid.rehearse(scene.world);
      vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
      counts[0] = counts[1] = 0;
      app_fluid.start_report();
      sampling = true;
      vTaskDelay(pdMS_TO_TICKS(SCENE_MS));
      sampling = false;
      ESP_LOGI("fluid", "SCENE %s", scene.name);
      app_fluid.ask_report();
      vTaskDelay(pdMS_TO_TICKS(200));
      dump(scene.name);
    }
    printf("PROFILE done\n");
    app_fluid.stop_rehearsing();
    vTaskDelete(nullptr);
  };
  xTaskCreatePinnedToCore(play, "profile", 4096, nullptr, 2, nullptr, 0);
}

}  // namespace profile
