#pragma once
// Plays sound to the preview in place of the board's microphones: a file at its real speed, or a pipe as it fills.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fcntl.h>
#include <string>
#include <unistd.h>

class PretendMicrophone {
 public:
  // 16 kHz, 16 bits, two channels, no header.
  void play(const std::string &path) {
    if (file_ >= 0)
      close(file_);
    file_ = open(path.c_str(), O_RDONLY | O_NONBLOCK);
    begun_ = std::chrono::steady_clock::now();
    played_ = 0;
  }

  template<typename Hear> void step(Hear &&hear) {
    if (file_ < 0)
      return;
    const std::chrono::duration<double> since = std::chrono::steady_clock::now() - begun_;
    const int64_t due = (int64_t) (since.count() * 16000) - played_;
    int16_t pairs[2 * 1024];
    const ssize_t bytes = read(file_, pairs, std::clamp<int64_t>(due, 0, 1024) * 4);
    if (bytes <= 0)
      return;
    played_ += bytes / 4;
    hear(pairs, bytes / 2);
  }

 protected:
  int file_ = -1;
  int64_t played_ = 0;
  std::chrono::steady_clock::time_point begun_;
};
inline PretendMicrophone pretend_microphone;
