#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include "esphome/components/lvgl/lvgl_esphome.h"
#include "esphome/core/time.h"
#include "picture_loader.h"

static constexpr int SCREEN = 466;
static constexpr uint32_t RETRY_MS = 60000;

// 0 until the clock is set.
inline time_t known_time(const esphome::ESPTime &now) { return now.is_valid() ? now.timestamp : 0; }

struct View {
  const char *name;
  // The square of the original picture that fills the screen. It leaves out the captions printed on it.
  float original, left, top, size;
  std::string url{};         // "{frame}" becomes the Moon picture for this hour
  uint32_t refresh_ms{0};
  uint16_t *pixels{nullptr};
  lv_image_dsc_t image{};
  time_t updated{0};
  uint32_t due{0};           // millis() of the next download
  bool failed{false};        // the latest download

  bool hourly() const { return this->url.find("{frame}") != std::string::npos; }
};

inline View views[] = {
    {"Earth", 678, 11, 5, 656},
    {"Sun", 512, 30, 30, 452},
    {"Moon", 730, 0, 0, 730},
};
static constexpr int VIEW_COUNT = sizeof(views) / sizeof(views[0]);

// NASA drew the Moon for every hour of 2026, numbered from 1. After 2026 this steps back 12 lunar months
// (354 days) at a time, to an hour of 2026 with nearly the same phase.
inline int moon_frame(time_t now) {
  static constexpr double START_2026 = 1767225600, HOURS = 8760, TWELVE_MONTHS = 12 * 29.530589 * 24;
  double hour = std::max(0.0, (now - START_2026) / 3600);
  while (hour >= HOURS) hour -= TWELVE_MONTHS;
  return (int) hour + 1;
}

// "Sat, 26 Dec 2026 15:15:13 GMT"; 0 when it is anything else. The board's C library has no timegm().
inline time_t parse_http_date(const std::string &text) {
  static const char MONTHS[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char name[4] = {};
  int day, year, hour, minute, second;
  if (std::sscanf(text.c_str(), "%*3s, %d %3s %d %d:%d:%d", &day, name, &year, &hour, &minute, &second) != 6)
    return 0;
  const char *found = std::strstr(MONTHS, name);
  if (found == nullptr || std::strlen(name) != 3)
    return 0;
  const int month = (found - MONTHS) / 3 + 1;
  // Days since 1970, counting years from March so that leap days come last.
  const int y = month > 2 ? year : year - 1;
  const int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * ((month + 9) % 12) + 2) / 5 + day - 1 - 719468;
  return (time_t) days * 86400 + hour * 3600 + minute * 60 + second;
}

// Shrinks the chosen square of a picture to the screen, averaging the pixels each screen pixel covers.
class Framer {
 public:
  void start(const View &view, const uint16_t *source, int width) {
    const float scale = (float) width / view.original;
    this->source_ = source;
    this->width_ = width;
    this->row_ = 0;
    for (int i = 0; i < SCREEN; i++) {
      this->columns_[i] = span_((view.left + view.size * i / SCREEN) * scale, view.size / SCREEN * scale, width);
      this->rows_[i] = span_((view.top + view.size * i / SCREEN) * scale, view.size / SCREEN * scale, width);
    }
  }

  // Fills rows for about `budget_ms`. Returns true when the picture is complete.
  bool step(uint16_t *target, uint32_t budget_ms) {
    const uint32_t start = esphome::millis();
    while (this->row_ < SCREEN && esphome::millis() - start < budget_ms) {
      this->fill_row_(target + this->row_ * SCREEN, this->rows_[this->row_]);
      this->row_++;
    }
    return this->row_ == SCREEN;
  }

 protected:
  static constexpr int COVERED = 3;  // enough while a screen pixel covers at most two source pixels
  struct Span {
    uint16_t first;
    uint16_t weights[COVERED];  // of 256
  };

  static Span span_(float from, float length, int limit) {
    Span span{(uint16_t) std::clamp((int) from, 0, limit - COVERED), {}};
    int left = 256;
    for (int i = 0; i < COVERED; i++) {
      const float covered = std::min(from + length, span.first + i + 1.0f) - std::max(from, (float) span.first + i);
      const int weight = i == COVERED - 1 ? left : std::clamp((int) (covered / length * 256 + 0.5f), 0, left);
      span.weights[i] = weight;
      left -= weight;
    }
    return span;
  }

  void fill_row_(uint16_t *target, const Span &rows) const {
    for (int x = 0; x < SCREEN; x++) {
      const Span &columns = this->columns_[x];
      uint32_t red = 0, green = 0, blue = 0;
      for (int row = 0; row < COVERED; row++) {
        if (rows.weights[row] == 0)
          continue;
        const uint16_t *source = this->source_ + (rows.first + row) * this->width_ + columns.first;
        for (int column = 0; column < COVERED; column++) {
          const uint32_t weight = (uint32_t) rows.weights[row] * columns.weights[column];
          red += weight * (source[column] >> 11);
          green += weight * ((source[column] >> 5) & 63);
          blue += weight * (source[column] & 31);
        }
      }
      target[x] = ((red + 32768) >> 16) << 11 | ((green + 32768) >> 16) << 5 | (blue + 32768) >> 16;
    }
  }

  const uint16_t *source_{nullptr};
  int width_{0};
  int row_{0};
  Span columns_[SCREEN];
  Span rows_[SCREEN];
};

// Keeps all the views downloaded and fresh, so a tap changes the picture at once.
class Porthole {
 public:
  View &view() { return views[this->selected_]; }
  void next() { this->selected_ = (this->selected_ + 1) % VIEW_COUNT; }

  // Does the next bit of work. Returns true when the view on screen has something new to show.
  bool step(esphome::http_request::HttpRequestComponent *http, esphome::runtime_image::RuntimeImage *image,
            time_t now, bool online) {
    if (this->loading_ == nullptr)
      return this->start_next_(http, image, now, online);
    View &view = *this->loading_;
    if (this->framing_) {
      if (!this->framer_.step(this->spare_, STEP_MS))
        return false;
      this->finish_(view, now);
      image->release();
      return &view == &this->view();
    }
    if (this->loader_.step(image)) {
      const int width = image->get_width();
      if (width != image->get_height() || width > view.original * 1.2f || !this->reserve_spare_()) {
        ESP_LOGW("porthole", "%s: cannot use a %d x %d picture", view.name, width, image->get_height());
        image->release();
        return this->fail_(view);
      }
      this->framer_.start(view, reinterpret_cast<const uint16_t *>(image->get_data_start()), width);
      this->framing_ = true;
      return false;
    }
    return this->loader_.busy() ? false : this->fail_(view);
  }

  std::string status(time_t now) {
    const View &view = this->view();
    if (view.pixels == nullptr)
      return view.failed ? "can't reach it, trying again" : "on its way";
    if (now == 0)
      return "latest photo";
    const int minutes = std::max<long>(0, (long) (now - view.updated) / 60);
    if (minutes < 1)
      return "updated just now";
    return "updated " + (minutes < 90 ? std::to_string(minutes) + " min ago" : std::to_string((minutes + 30) / 60) + " h ago");
  }

 protected:
  static constexpr uint32_t STEP_MS = 10;

  bool start_next_(esphome::http_request::HttpRequestComponent *http, esphome::runtime_image::RuntimeImage *image,
                   time_t now, bool online) {
    if (!online)
      return false;
    for (int i = 0; i < VIEW_COUNT; i++) {  // the view on screen first
      View &view = views[(this->selected_ + i) % VIEW_COUNT];
      if ((int32_t) (esphome::millis() - view.due) < 0)
        continue;
      if (view.hourly() && now == 0)
        continue;  // only the Moon needs the clock, which can take half a minute to arrive
      std::string url = view.url;
      if (view.hourly()) {
        char frame[8];
        std::snprintf(frame, sizeof(frame), "%04d", moon_frame(now));
        url.replace(url.find("{frame}"), 7, frame);
      }
      ESP_LOGI("porthole", "%s: %s", view.name, url.c_str());
      this->loading_ = &view;
      this->loader_.start(http, image, url);
      break;
    }
    return false;
  }

  void finish_(View &view, time_t now) {
    std::swap(view.pixels, this->spare_);
    view.image.header.magic = LV_IMAGE_HEADER_MAGIC;
    view.image.header.cf = LV_COLOR_FORMAT_RGB565;
    view.image.header.w = view.image.header.h = SCREEN;
    view.image.header.stride = SCREEN * 2;
    view.image.data_size = SCREEN * SCREEN * 2;
    view.image.data = reinterpret_cast<const uint8_t *>(view.pixels);
    // The Moon pictures were all drawn in advance, so their file dates mean nothing.
    const time_t made = view.hourly() ? 0 : parse_http_date(this->loader_.last_modified());
    view.updated = made == 0 ? now : made;
    view.failed = false;
    view.due = esphome::millis() + view.refresh_ms;
    this->framing_ = false;
    this->loading_ = nullptr;
  }

  // Keeps the old picture, if there is one.
  bool fail_(View &view) {
    view.failed = true;
    view.due = esphome::millis() + std::min(RETRY_MS, view.refresh_ms);
    this->loading_ = nullptr;
    return &view == &this->view();
  }

  // New pictures are drawn here and then swapped in, so the screen never shows half of one.
  bool reserve_spare_() {
    if (this->spare_ == nullptr)
      this->spare_ = esphome::RAMAllocator<uint16_t>().allocate(SCREEN * SCREEN);
    return this->spare_ != nullptr;
  }

  int selected_{0};
  View *loading_{nullptr};
  bool framing_{false};
  uint16_t *spare_{nullptr};
  PictureLoader loader_;
  Framer framer_;
};

inline Porthole porthole;
