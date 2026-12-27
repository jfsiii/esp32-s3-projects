#pragma once
// Runs the dish on one core while the other draws it.
#include "esphome/components/display/display.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#ifdef FLUID_IN_BLOOD
#include "fluid_blood.h"
#else
#include "fluid.h"
#endif
#ifdef USE_ESP32
#include <driver/gpio.h>
#include <hal/gpio_ll.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#ifndef FLUID_PULL
#define FLUID_PULL 3  // how strong gravity is at the start
#endif

#ifdef USE_ESP32
// Sends strips of pixels in the background, so the next one can be painted meanwhile. ESPHome's own driver waits.
// It shares the bus that ESPHome set up, after ESPHome has started the screen.
class ScreenWire {
 public:
  static constexpr int STRIPS = 4;  // each core paints one while others are on their way

  struct Strip {
    uint16_t *pixels;

   protected:
    friend ScreenWire;
    static constexpr int PARTS = 6;
    ScreenWire *wire;
    spi_transaction_ext_t parts[PARTS];
    int used;
  };

  bool setup(size_t most_bytes) {
    spi_device_interface_config_t config = {};
    config.clock_speed_hz = 40000000;
    config.spics_io_num = -1;
    config.queue_size = STRIPS * Strip::PARTS;
    config.flags = SPI_DEVICE_HALFDUPLEX | SPI_DEVICE_NO_DUMMY | SPI_DEVICE_NO_RETURN_RESULT;
    config.pre_cb = select;
    config.post_cb = release;
    free_ = xQueueCreate(STRIPS, sizeof(Strip *));
    for (Strip &strip : strips_) {
      strip.wire = this;
      // The driver sends straight from memory only when it is internal.
      strip.pixels = (uint16_t *) heap_caps_malloc(most_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
      if (strip.pixels == nullptr)
        break;
      give_back(&strip);
      strip_count_++;
    }
    const esp_err_t added = spi_bus_add_device(SPI2_HOST, &config, &device_);
    ESP_LOGI("fluid", "%d strips, %u KB of fast memory left, largest piece %u KB, screen %s", strip_count_,
             (unsigned) heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
             (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024,
             esp_err_to_name(added));
    // With one strip for each core, they still take turns; with one in all, core 0 could hold the only one.
    return strip_count_ >= 2 && added == ESP_OK;
  }

  // A strip that is free to paint, waiting for one if need be. Either core may ask.
  Strip *take() {
    Strip *strip;
    xQueueReceive(free_, &strip, portMAX_DELAY);
    return strip;
  }
  void give_back(Strip *strip) { xQueueSend(free_, &strip, 0); }

  // Sends it, after which it is free again.
  void send(Strip &strip, int left, int top, int width, int rows) {
    esphome::LockGuard guard(lock_);  // a strip's parts have to follow each other
    strip.used = 0;
    left += 6;  // the panel is wider than the glass
    corners(strip, 0x2B, top, top + rows - 1);
    corners(strip, 0x2A, left, left + width - 1);
    const uint8_t *from = reinterpret_cast<const uint8_t *>(strip.pixels);
    for (size_t bytes = width * rows * 2, sent = 0; sent < bytes;) {
      const size_t size = std::min<size_t>(bytes - sent, MOST_AT_ONCE);
      spi_transaction_ext_t &part = strip.parts[strip.used];
      part = {};
      part.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_MODE_QIO;
      if (sent == 0) {
        part.command_bits = 8;
        part.address_bits = 24;
        part.base.cmd = 0x32;
        part.base.addr = 0x2C00;
      }
      part.base.tx_buffer = from + sent;
      part.base.length = size * 8;
      sent += size;
      queue(strip, (sent == size ? FIRST : 0) | (sent == bytes ? LAST | FREE : 0));
    }
  }

 protected:
  static constexpr size_t MOST_AT_ONCE = 4092;  // what ESPHome set the bus up for
  static constexpr gpio_num_t SELECT = GPIO_NUM_12;
  // Kept in the low bits of the pointer to the strip.
  static constexpr uintptr_t FIRST = 1, LAST = 2, FREE = 4, BITS = 7;

  alignas(BITS + 1) struct AlignedStrip : Strip {
  } strips_[STRIPS] = {};
  int strip_count_ = 0;
  QueueHandle_t free_ = nullptr;
  esphome::Mutex lock_;
  spi_device_handle_t device_ = nullptr;

  // These run in an interrupt.
  static void select(spi_transaction_t *part);
  static void release(spi_transaction_t *part);

  void queue(Strip &strip, uintptr_t bits) {
    spi_transaction_t *part = &strip.parts[strip.used++].base;
    part->user = (void *) ((uintptr_t) &strip | bits);
    spi_device_queue_trans(device_, part, portMAX_DELAY);
  }

  void corners(Strip &strip, uint32_t command, int from, int to) {
    spi_transaction_ext_t &part = strip.parts[strip.used];
    part = {};
    part.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_USE_TXDATA;
    part.command_bits = 8;
    part.address_bits = 24;
    part.base.cmd = 0x02;
    part.base.addr = command << 8;
    part.base.length = 32;
    const uint8_t data[4] = {(uint8_t) (from >> 8), (uint8_t) from, (uint8_t) (to >> 8), (uint8_t) to};
    memcpy(part.base.tx_data, data, 4);
    queue(strip, FIRST | LAST);
  }
};

void IRAM_ATTR ScreenWire::select(spi_transaction_t *part) {
  if ((uintptr_t) part->user & FIRST)
    gpio_ll_set_level(&GPIO, SELECT, 0);
}
void IRAM_ATTR ScreenWire::release(spi_transaction_t *part) {
  const uintptr_t user = (uintptr_t) part->user;
  if (user & LAST)
    gpio_ll_set_level(&GPIO, SELECT, 1);
  if (user & FREE) {
    Strip *strip = (Strip *) (user & ~BITS);
    BaseType_t woke = pdFALSE;
    xQueueSendFromISR(strip->wire->free_, &strip, &woke);
    if (woke)
      portYIELD_FROM_ISR();
  }
}
#endif

class FluidApp {
 public:
  fluid::World world;  // the sensors and the finger write here, on the main loop
  fluid::Ear ear;

  void setup() {
    shine_.mercury();
    dish_.pour();
    dish_.copy_spots(shown_);
#ifdef USE_ESP32
    fast_loop_.start();
    // The main loop has core 1, so the liquid gets core 0. The painter comes first there so that core 1 doesn't wait
    // for it, but it stands back when the liquid falls behind.
    help_ = xSemaphoreCreateBinary();
    helped_ = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore([](void *app) { static_cast<FluidApp *>(app)->help(); }, "paint", 4096, this, 2, nullptr, 0);
    xTaskCreatePinnedToCore([](void *app) { static_cast<FluidApp *>(app)->flow(); }, "fluid", 4096, this, 1, nullptr, 0);
#else
    pixels_ = new uint16_t[ROWS * fluid::SCREEN];
    last_us_ = now_us();
#endif
  }

  void next_liquid() {
    bloody_ = !bloody_;
    if (bloody_)
      shine_.blood();
    else
      shine_.mercury();
  }

  // The next way gravity feels; liquid/dish.blood has what they are. It jumps once for each, so 1 to 4 times.
  void next_pull() {
#ifdef FLUID_IN_BLOOD  // the C++ liquid has only the first
    pull_ = (pull_ + 1) % PULLS;
    jumps_ = pull_ + 1;
    jump_frame_ = 0;
    ESP_LOGI("fluid", "pull %u", (unsigned) pull_);
#endif
  }

  void draw(esphome::display::Display &screen) {
#ifdef USE_ESP32
    if (!wired_) {
      if (wire_failed_)
        return;
      wired_ = wire_.setup(ROWS * fluid::SCREEN * 2);
      wire_failed_ = !wired_;
      if (wire_failed_) {
        ESP_LOGE("fluid", "Can't reach the screen");
        return;
      }
    }
#endif
    if (rehearsing_)
      world = rehearsal_;
    else
      world.loudness = ear.loudness() > heard_ ? ear.loudness() : heard_;
    world.liquid = bloody_;
    world.pull = pull_;
    if (jumps_ > 0) {
      if (jump_frame_ < JUMP_FRAMES / 4)
        world.loudness = 0.8f;
      if (++jump_frame_ == JUMP_FRAMES) {
        jump_frame_ = 0;
        jumps_--;
      }
    }
    if (start_report_.exchange(false))
      clear_report();
    if (ask_report_.exchange(false))
      report();
    const int64_t begun = now_us();
    {
      esphome::LockGuard guard(lock_);
      input_ = world;
#ifdef USE_ESP32
      if (shown_step_ == drawn_step_)
        return;  // nothing has moved since the last frame
      drawn_step_ = shown_step_;
#endif
      memcpy(drawn_, shown_, sizeof(drawn_));
    }
#ifndef USE_ESP32
    // The preview has no second core, so it catches up here.
    for (int steps = 0; now_us() - last_us_ > STEP_US && steps < 6; steps++) {
      dish_.step(world);
      last_us_ += STEP_US;
    }
    if (now_us() - last_us_ > STEP_US)
      last_us_ = now_us();
    dish_.copy_spots(shown_);
#endif
    const int64_t start = now_us();
    surface_.lay(drawn_);
    const int64_t laid = now_us();
    surface_.smooth(3);
    const int64_t smoothed = now_us();
    for (fluid::Painter &painter : painters_)
      painter.look_from(world.tilt_x, world.tilt_y);
    job_count_ = 0;
    for (int band = 0; band < fluid::Painter::BANDS; band += STACK) {
      const int last = std::min(band + STACK, fluid::Painter::BANDS) - 1;
      // Only what is wet now, or was in the last frame and needs wiping.
      fluid::Surface::Extent wet;
      for (int i = band; i <= last; i++) {
        const auto pixels = fluid::Painter::wet_pixels(surface_, i);
        wet.include(pixels.from, pixels.to);
      }
      fluid::Surface::Extent area = wet;
      area.include(was_wet_[band / STACK].from, was_wet_[band / STACK].to);
      was_wet_[band / STACK] = wet;
#ifdef FLUID_IN_BLOOD
      // The dots that say how strong gravity is are painted every frame, wet or dry. The screen takes strips
      // that start and end on an even pixel, and skews the others.
      if (band * fluid::Painter::BAND <= DOT_Y + DOT && (last + 1) * fluid::Painter::BAND > DOT_Y - DOT)
        area.include((fluid::SCREEN / 2 - 2 * DOT_APART - DOT) & ~3, (fluid::SCREEN / 2 + 2 * DOT_APART + DOT + 3) & ~3);
#endif
      if (area.to <= area.from)
        continue;
      int round_left = fluid::SCREEN, round_right = 0;
      for (int i : {band, last}) {
        int left, width;
        fluid::Painter::span(i, &left, &width);
        round_left = std::min(round_left, left);
        round_right = std::max(round_right, left + width);
      }
      const int left = std::max<int>(area.from, round_left);
      const int width = std::min<int>(area.to, round_right) - left;
      if (width <= 0)
        continue;
      jobs_[job_count_++] = {band, last, left, width};
      sent_ += width * std::min(ROWS, fluid::SCREEN - band * fluid::Painter::BAND);
    }
    sends_ += job_count_;
    next_job_ = 0;
    int64_t sending = 0;
#ifdef USE_ESP32
    xSemaphoreGive(help_);
    while (const Job *job = next_job())
      sending += do_job(*job, painters_[0]);
    const int64_t waiting = now_us();
    xSemaphoreTake(helped_, portMAX_DELAY);
    sending += now_us() - waiting;
#else
    while (const Job *job = next_job()) {
      paint(*job, painters_[0], pixels_);
      screen.draw_pixels_at(job->left, job->top(), job->width, job->rows(), reinterpret_cast<const uint8_t *>(pixels_),
                            esphome::display::COLOR_BITNESS_565, true, 0, 0, 0);
    }
#endif
    const int64_t done = now_us();
    lay_us_ += laid - start;
    smooth_us_ += smoothed - laid;
    paint_us_ += done - smoothed - sending;
    send_us_ += sending;
    worst_frame_us_ = std::max(worst_frame_us_, done - begun);
    frames_++;
  }

  // For the preview, which has no microphone.
  void pretend_sound(float loudness) { heard_ = loudness; }

  // Plays a scene in place of the sensors, for the profiler. These four may be called from any task.
  void rehearse(const fluid::World &scene) {
    rehearsal_ = scene;
    rehearsing_ = true;
  }
  void stop_rehearsing() { rehearsing_ = false; }
  void start_report() { start_report_ = true; }
  void ask_report() { ask_report_ = true; }

  void clear_report() {
    lay_us_ = smooth_us_ = paint_us_ = send_us_ = worst_frame_us_ = sent_ = 0;
    frames_ = sends_ = helps_ = 0;
    steps_ = step_us_ = worst_step_us_ = 0;
    reported_us_ = now_us();
  }

  void report() {
    if (frames_ == 0)
      return;
    const int64_t now = now_us();
    const float seconds = (now - reported_us_) / 1e6f, each = 1000.0f * frames_;
    const uint32_t steps = steps_;
    ESP_LOGI("fluid", "%.1f frames/s: lay %.1f, smooth %.1f, paint %.1f, wait %.1f ms, worst frame %.1f ms",
             frames_ / seconds, lay_us_ / each, smooth_us_ / each, paint_us_ / each, send_us_ / each,
             worst_frame_us_ / 1000.0f);
    ESP_LOGI("fluid", "%.0f steps/s, %.1f ms each, worst %.1f ms; %.0f%% of the screen in %.0f strips, %.0f%% by core 0",
             steps / seconds, steps ? step_us_ / 1000.0f / steps : 0.0f, worst_step_us_ / 1000.0f,
             100.0f * sent_ / frames_ / (fluid::SCREEN * fluid::SCREEN), (float) sends_ / frames_,
             sends_ ? 100.0f * helps_ / sends_ : 0.0f);
    ESP_LOGI("fluid", "tilt %.2f, %.2f; spin %.2f; sound %.0f dB, room %.0f dB, loudness %.2f", world.tilt_x,
             world.tilt_y, world.spin, ear.level(), ear.room(), world.loudness);
    clear_report();
  }

 protected:
  static constexpr int STACK = 4;  // bands sent to the screen at once
  static constexpr int ROWS = STACK * fluid::Painter::BAND;
  static constexpr int64_t STEP_US = 1000000 / 60;
  static constexpr int STRIP_COUNT = fluid::Painter::BANDS / STACK + 1;

  // A strip of the screen to paint.
  struct Job {
    int first, last, left, width;
    int top() const { return first * fluid::Painter::BAND; }
    int rows() const { return std::min(ROWS, fluid::SCREEN - top()); }
  };
  Job jobs_[STRIP_COUNT];
  int job_count_ = 0;
  std::atomic<int> next_job_{0};

  const Job *next_job() {
    const int at = next_job_++;
    return at < job_count_ ? &jobs_[at] : nullptr;
  }

  void paint(const Job &job, fluid::Painter &painter, uint16_t *pixels) {
    for (int i = job.first; i <= job.last; i++)
      painter.paint(surface_, shine_, i, job.left, job.width, pixels + (i - job.first) * fluid::Painter::BAND * job.width);
#ifdef FLUID_IN_BLOOD
    dots(job, pixels);
#endif
  }

  // As many white dots near the top as the liquid jumps for this pull, to tell which is on while playing.
  static constexpr int DOT = 8, DOT_APART = 26, DOT_Y = 40;
  void dots(const Job &job, uint16_t *pixels) const {
    const int top = job.top(), count = pull_ + 1;
    const int from = std::max(top, DOT_Y - DOT), to = std::min(top + job.rows() - 1, DOT_Y + DOT);
    for (int dot = 0; dot < count; dot++) {
      const int middle = fluid::SCREEN / 2 + (2 * dot - (count - 1)) * DOT_APART / 2;
      for (int y = from; y <= to; y++)
        for (int x = std::max(job.left, middle - DOT); x <= std::min(job.left + job.width - 1, middle + DOT); x++) {
          const int far = (x - middle) * (x - middle) + (y - DOT_Y) * (y - DOT_Y);
          if (far <= DOT * DOT)  // a dark rim keeps it apart from bright liquid
            pixels[(y - top) * job.width + x - job.left] = far <= (DOT - 2) * (DOT - 2) ? 0xFFFF : 0;
        }
    }
  }

  fluid::Dish dish_;
  fluid::Surface surface_{};
  fluid::Shine shine_;
  fluid::Painter painters_[2];  // one for each core
  fluid::Spot shown_[fluid::COUNT], drawn_[fluid::COUNT];
  fluid::World input_;
  esphome::Mutex lock_;
  fluid::Surface::Extent was_wet_[STRIP_COUNT];
  uint16_t *pixels_ = nullptr;
  bool bloody_ = false;
  static constexpr uint32_t PULLS = 4, JUMP_FRAMES = 24;
  uint32_t pull_ = FLUID_PULL, jumps_ = 0, jump_frame_ = 0;
  float heard_ = 0;
  int64_t last_us_ = 0, reported_us_ = 0;
  int64_t lay_us_ = 0, smooth_us_ = 0, paint_us_ = 0, send_us_ = 0;
  int64_t worst_frame_us_ = 0, sent_ = 0;
  uint32_t frames_ = 0, sends_ = 0;
  std::atomic<uint32_t> helps_{0};
  std::atomic<uint32_t> steps_{0}, step_us_{0}, worst_step_us_{0};
  fluid::World rehearsal_;
  std::atomic<bool> rehearsing_{false}, start_report_{false}, ask_report_{false};

#ifdef USE_ESP32
  esphome::HighFrequencyLoopRequester fast_loop_;
  ScreenWire wire_;
  bool wired_ = false, wire_failed_ = false;
  SemaphoreHandle_t help_ = nullptr, helped_ = nullptr;
  uint32_t shown_step_ = 1, drawn_step_ = 0;  // under lock_
  // How long core 0 has painted since the liquid's step was due, and how long it may. Both in microseconds.
  std::atomic<uint32_t> helped_us_{0}, spare_us_{0};

  static int64_t now_us() { return esp_timer_get_time(); }

  // Returns how long it waited for the screen.
  int64_t do_job(const Job &job, fluid::Painter &painter) {
    const int64_t start = now_us();
    ScreenWire::Strip *strip = wire_.take();
    const int64_t waited = now_us() - start;
    paint(job, painter, strip->pixels);
    wire_.send(*strip, job.left, job.top(), job.width, job.rows());
    return waited;
  }

  // Paints strips on core 0 while core 1 paints others.
  void help() {
    while (true) {
      xSemaphoreTake(help_, portMAX_DELAY);
      while (helped_us_ < spare_us_) {
        const Job *job = next_job();
        if (job == nullptr)
          break;
        const int64_t start = now_us();
        const int64_t waited = do_job(*job, painters_[1]);
        helped_us_ += now_us() - start - waited;
        helps_++;
      }
      xSemaphoreGive(helped_);
    }
  }

  static constexpr int64_t MARGIN_US = 2500;  // for the strip it may be in the middle of, and the idle task

  void flow() {
    int64_t due = now_us();
    while (true) {
      fluid::World world;
      {
        esphome::LockGuard guard(lock_);
        world = input_;
      }
      const int64_t start = now_us();
      const uint32_t helped = helped_us_;
      dish_.step(world);
      const uint32_t took = now_us() - start - (helped_us_ - helped);  // the painter interrupts it
      step_us_ += took;
      if (took > worst_step_us_)
        worst_step_us_ = took;
      steps_++;
      {
        esphome::LockGuard guard(lock_);
        dish_.copy_spots(shown_);
        shown_step_++;
      }
      due += STEP_US;
      const int64_t spare = due - now_us();
      if (spare < -4 * STEP_US)
        due = now_us();  // too far behind to catch up
      spare_us_ = std::max<int64_t>(0, STEP_US - took - MARGIN_US);
      vTaskDelay(std::max<int>(1, spare > 0 ? pdMS_TO_TICKS(spare / 1000) : 1));  // always lets the idle task run
      helped_us_ = 0;
    }
  }
#else
  static int64_t now_us() { return (int64_t) esphome::micros(); }
#endif
};

inline FluidApp app_fluid;
