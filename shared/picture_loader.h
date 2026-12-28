#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include "esphome/components/http_request/http_request.h"
#include "esphome/components/runtime_image/runtime_image.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

// Downloads and decodes a JPEG a little per call, so touch and drawing carry on meanwhile.
// ESPHome's online_image waits for its connection (0.8 s here). http_request.get does not, but
// copies the response into the chip's small internal memory, where a picture does not fit.
class PictureLoader : public esphome::runtime_image::DecodeSource {
 public:
  void start(esphome::http_request::HttpRequestComponent *http, esphome::runtime_image::RuntimeImage *image,
             const std::string &url) {
    this->stop(image);
    this->started_ = esphome::millis();
    this->longest_step_ = 0;
    this->request_ = http->begin(url.c_str(), "GET", "", {}, {"last-modified"}, TIMEOUT_MS);
    if (this->request_ == nullptr)
      this->fail_(image, "could not start the download");
    else
      this->stage_ = Stage::CONNECT;
  }

  void stop(esphome::runtime_image::RuntimeImage *image) {
    this->stage_ = Stage::IDLE;
    this->end_request_();
    image->release();
    this->free_file_();
  }

  bool busy() const { return this->stage_ != Stage::IDLE; }
  // When the server says the latest picture was made, as an HTTP date; empty if it does not say.
  const std::string &last_modified() const { return this->last_modified_; }

  // Does the next bit of work. Returns true once, when the image is ready to show.
  bool step(esphome::runtime_image::RuntimeImage *image) {
    if (this->stage_ == Stage::IDLE)
      return false;
    const uint32_t start = esphome::millis();
    const Stage stage = this->stage_;
    const bool ready = stage == Stage::CONNECT ? this->connect_(image)
                       : stage == Stage::READ  ? this->read_file_(image)
                                               : this->decode_(image);
    const uint32_t took = esphome::millis() - start;
    if (took > this->longest_step_) {
      this->longest_step_ = took;
      this->longest_stage_ = stage;
    }
    if (ready) {
      ESP_LOGI("picture", "ready after %u ms; longest step %u ms, while %s; free memory %u internal, %u external",
               (unsigned) (esphome::millis() - this->started_), (unsigned) this->longest_step_,
               this->longest_stage_ == Stage::CONNECT ? "connecting"
               : this->longest_stage_ == Stage::READ  ? "downloading"
                                                      : "decoding",
               (unsigned) Memory(Memory::ALLOC_INTERNAL).get_free_heap_size(),
               (unsigned) Memory(Memory::ALLOC_EXTERNAL).get_free_heap_size());
    }
    return ready;
  }

  // The decoder reads the downloaded file through these two.
  int32_t read(uint8_t *buffer, uint32_t length) override {
    length = std::min<uint32_t>(length, this->size_ - this->position_);
    std::memcpy(buffer, this->file_ + this->position_, length);
    this->position_ += length;
    return length;
  }
  bool seek(uint32_t position) override {
    this->position_ = std::min<size_t>(position, this->size_);
    return position <= this->size_;
  }

 protected:
  using Memory = esphome::RAMAllocator<uint8_t>;
  enum class Stage : uint8_t { IDLE, CONNECT, READ, DECODE };

  static constexpr uint32_t TIMEOUT_MS = 5000;
  static constexpr uint32_t STEP_MS = 10;
  static constexpr size_t LARGEST_FILE = 1024 * 1024;

  bool connect_(esphome::runtime_image::RuntimeImage *image) {
    using esphome::http_request::HttpRequestProgress;
    const auto progress = this->request_->poll();
    if (progress == HttpRequestProgress::HTTP_REQUEST_PROGRESS_PENDING)
      return false;
    if (progress == HttpRequestProgress::HTTP_REQUEST_PROGRESS_FAILED || this->request_->status_code != 200)
      return this->fail_(image, "download refused");
    const size_t size = this->request_->content_length;
    if (size == 0 || size > LARGEST_FILE)
      return this->fail_(image, "unusable file size");
    this->file_ = Memory().allocate(size);
    if (this->file_ == nullptr)
      return this->fail_(image, "out of memory");
    this->last_modified_ = this->request_->get_response_header("last-modified");
    this->size_ = size;
    this->position_ = 0;
    this->last_data_ = esphome::millis();
    this->stage_ = Stage::READ;
    return false;
  }

  bool read_file_(esphome::runtime_image::RuntimeImage *image) {
    const uint32_t start = esphome::millis();
    while (this->position_ < this->size_) {
      const int count = this->request_->read_available(this->file_ + this->position_,
                                                       std::min<size_t>(this->size_ - this->position_, 4096));
      const uint32_t now = esphome::millis();
      if (count < 0)
        return this->fail_(image, "download broke off");
      if (count == 0) {
        if (this->request_->is_read_complete() || now - this->last_data_ >= TIMEOUT_MS)
          return this->fail_(image, "download incomplete");
        return false;
      }
      this->position_ += count;
      this->last_data_ = now;
      if (now - start >= STEP_MS)
        return false;
    }
    this->end_request_();
    if (!image->begin_decode(this->size_, esphome::runtime_image::JPEG) || image->begin_source(this) != 0)
      return this->fail_(image, "not a usable JPEG");
    this->stage_ = Stage::DECODE;
    return false;
  }

  bool decode_(esphome::runtime_image::RuntimeImage *image) {
    const uint32_t start = esphome::millis();
    int result;
    do {
      result = image->decode_step();
    } while (result == esphome::runtime_image::DECODE_STEP_MORE && esphome::millis() - start < STEP_MS);
    if (result == esphome::runtime_image::DECODE_STEP_MORE)
      return false;
    if (result != esphome::runtime_image::DECODE_STEP_DONE || !image->end_decode())
      return this->fail_(image, "could not decode");
    this->stage_ = Stage::IDLE;
    this->free_file_();
    return true;
  }

  bool fail_(esphome::runtime_image::RuntimeImage *image, const char *reason) {
    ESP_LOGW("picture", "%s", reason);
    this->stop(image);
    return false;
  }

  void end_request_() {
    if (this->request_ != nullptr)
      this->request_->end();
    this->request_.reset();
  }

  // Only after the image has finished or been released, because its decoder reads from the file.
  void free_file_() {
    if (this->file_ != nullptr)
      Memory().deallocate(this->file_, this->size_);
    this->file_ = nullptr;
    this->size_ = 0;
    this->position_ = 0;
  }

  Stage stage_{Stage::IDLE};
  std::shared_ptr<esphome::http_request::HttpContainer> request_;
  std::string last_modified_;
  uint8_t *file_{nullptr};
  size_t size_{0};
  size_t position_{0};
  uint32_t last_data_{0};
  uint32_t started_{0};
  uint32_t longest_step_{0};
  Stage longest_stage_{Stage::IDLE};
};
