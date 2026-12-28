#pragma once
// Finds the note an alto saxophone is playing. No ESPHome in here, so test/test_tuner.cpp can run it on a Mac.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace tuner {

constexpr int SAMPLE_RATE = 16000;
constexpr int WRITTEN_ABOVE_CONCERT = 9;  // semitones: an alto's page says F sharp when the room hears A
constexpr float LOWEST_HZ = 130, HIGHEST_HZ = 1000;  // a little beyond the horn's low B flat and high F sharp

// The pitch of a moment of sound, or 0 when there is no clear one.
class PitchFinder {
 public:
  static constexpr int LONGEST = (int) (SAMPLE_RATE / LOWEST_HZ) + 2;
  static constexpr int COMPARED = 900;
  static constexpr int NEEDED = COMPARED + LONGEST;

  // How far the sound is from repeating after each delay (the YIN method); the pitch is the shortest delay that repeats
  // about as well as any. Looking for the strongest tone instead would often pick one above the note.
  float find(const int16_t *sound) {
    float total = 0;
    unlike_[0] = 1;
    for (int delay = 1; delay < LONGEST; delay++) {
      float sum = 0;
      for (int i = 0; i < COMPARED; i++) {
        const float gap = (float) (sound[i] - sound[i + delay]);
        sum += gap * gap;
      }
      total += sum;
      unlike_[delay] = total > 0 ? sum * delay / total : 1;
    }
    constexpr int shortest = (int) (SAMPLE_RATE / HIGHEST_HZ) - 1;
    float best = 1;
    for (int delay = shortest; delay < LONGEST - 1; delay++)
      if (is_dip(delay))
        best = std::min(best, bottom(delay).unlike);
    if (best > UNCLEAR)
      return 0;
    for (int delay = shortest; delay < LONGEST - 1; delay++)
      if (is_dip(delay) && bottom(delay).unlike <= best + ALLOWANCE)
        return in_range(SAMPLE_RATE / refine(delay));
    return 0;
  }

 protected:
  static constexpr float UNCLEAR = 0.2f;
  // From 0.03 to 0.06, every real recording comes out the same. Lower, high notes drop an octave; higher, low ones rise.
  static constexpr float ALLOWANCE = 0.04f;

  bool is_dip(int delay) const {
    return unlike_[delay] <= unlike_[delay - 1] && unlike_[delay] < unlike_[delay + 1];
  }
  static float in_range(float hz) { return hz >= LOWEST_HZ && hz <= HIGHEST_HZ ? hz : 0; }

  // The bottom of a dip, which falls between two samples. High notes have narrow dips, so the nearest sample can be
  // well above the bottom.
  struct Bottom {
    float delay, unlike;
  };
  Bottom bottom(int delay) const {
    const float before = unlike_[delay - 1], here = unlike_[delay], after = unlike_[delay + 1];
    const float bend = before - 2 * here + after, lean = before - after;
    if (bend <= 0)
      return {(float) delay, here};
    return {delay + lean / (2 * bend), std::max(0.0f, here - lean * lean / (8 * bend))};
  }

  // High notes repeat within a few samples, so measure across as many repeats as fit.
  float refine(int delay) const {
    float period = bottom(delay).delay;
    for (int repeats = 2; period * repeats < LONGEST - 2; repeats++) {
      const int near = (int) std::lround(period * repeats);
      int lowest = near;
      for (int other = near - 1; other <= near + 1; other++)
        if (unlike_[other] < unlike_[lowest])
          lowest = other;
      if (!is_dip(lowest))
        break;
      period = bottom(lowest).delay / repeats;
    }
    return period;
  }

  float unlike_[LONGEST];
};

// A note as the saxophone player reads it.
struct Note {
  int number = 0;  // as in MIDI, where 60 is middle C

  char letter() const { return "CCDEEFFGGABB"[number % 12]; }
  // 1 for a sharp, -1 for a flat, each as beginners usually meet it.
  int accidental() const {
    static constexpr int8_t SIGNS[12] = {0, 1, 0, -1, 0, 0, 1, 0, 1, 0, -1, 0};
    return SIGNS[number % 12];
  }
  int octave() const { return number / 12 - 1; }
  // Lines and spaces above the staff's bottom line, which is an E.
  int staff_step() const {
    static constexpr int8_t LETTERS[12] = {0, 0, 1, 2, 2, 3, 3, 4, 4, 5, 6, 6};
    constexpr int bottom_line = 4 * 7 + 2;
    return octave() * 7 + LETTERS[number % 12] - bottom_line;
  }
};

// What to show. It waits for a note to hold for a moment, so a squeak or a slide doesn't flash other notes.
class Tuner {
 public:
  struct Shown {
    bool any = false;      // a note to show
    bool playing = false;  // it's sounding now
    bool in_tune = false;
    Note note;
    float cents = 0;  // hundredths of a semitone, sharp above 0
  };

  explicit Tuner(float in_tune_cents = 20) : in_tune_cents_(in_tune_cents) {}

  // From the microphone's task: pairs of samples, one from each of the board's microphones.
  void hear(const int16_t *pairs, size_t count) {
    uint32_t at = heard_.load(std::memory_order_relaxed);
    for (size_t i = 0; i + 1 < count; i += 2, at++)
      sound_[at % KEPT] = (int16_t) ((pairs[i] + pairs[i + 1]) / 2);
    heard_.store(at, std::memory_order_release);
  }

  // From the main loop. False if too little new sound has come in.
  bool listen() {
    const uint32_t end = heard_.load(std::memory_order_acquire);
    if (end < PitchFinder::NEEDED || end - listened_ < STEP)
      return false;
    const uint32_t passed = end - listened_;
    steps_missed_ += passed / STEP - 1;
    listened_ = end;
    float sum = 0, squares = 0;
    for (int i = 0; i < PitchFinder::NEEDED; i++) {
      const uint32_t at = end - PitchFinder::NEEDED + i;
      const int sample = sound_[at % KEPT];
      // Smoothed a little, since the highest harmonics blur where a note repeats.
      latest_[i] = (int16_t) ((sound_[(at - 2) % KEPT] + 2 * sound_[(at - 1) % KEPT] + sample) / 4);
      sum += sample;
      squares += (float) sample * sample;
      peak_ = std::max(peak_, std::abs(sample));
    }
    const float mean = sum / PitchFinder::NEEDED;
    const float loudness = std::sqrt(std::max(0.0f, squares / PitchFinder::NEEDED - mean * mean));
    hz_ = loudness < QUIET ? 0 : finder_.find(latest_);
    update(passed);
    return true;
  }

  const Shown &shown() const { return shown_; }
  float hz() const { return hz_; }
  // For the log: the loudest sample since the last call, of 32767, and how many steps were too late to hear.
  int take_peak() { return std::exchange(peak_, 0); }
  uint32_t take_missed() { return std::exchange(steps_missed_, 0); }

  static constexpr int STEP = SAMPLE_RATE / 30;  // between looks at the sound

 protected:
  static constexpr int KEPT = 4096;     // the microphone would need 0.19 s to overwrite what is being read
  static constexpr float QUIET = 60;    // of 32767
  static constexpr int STEADY = 3;      // steps a new note has to hold
  static constexpr int OCTAVE_STEADY = 7;  // the same for an octave, which soft low notes can briefly sound like
  static constexpr uint32_t GONE = 5;   // steps without a note before it counts as stopped
  static constexpr uint32_t FORGOTTEN = SAMPLE_RATE * 10;  // samples without a note before the last one goes
  static constexpr float STAY = 0.6f;   // semitones a note may drift before it can become another
  static constexpr float LEEWAY = 5;    // cents, so that the ball doesn't flicker at the edge

  void update(uint32_t passed) {
    if (hz_ <= 0) {
      steady_ = 0;
      silent_ = std::min(silent_ + passed, FORGOTTEN);
      if (silent_ >= GONE * STEP)
        shown_.playing = shown_.in_tune = false;
      if (silent_ == FORGOTTEN)
        shown_.any = false;
      return;
    }
    silent_ = 0;
    const float written = 69 + 12 * std::log2(hz_ / 440) + WRITTEN_ABOVE_CONCERT;
    if (!shown_.playing || std::fabs(written - shown_.note.number) > STAY) {
      const int nearest = (int) std::lround(written);
      steady_ = nearest == next_ ? steady_ + 1 : 1;
      next_ = nearest;
      const bool octave = shown_.playing && std::abs(nearest - shown_.note.number) == 12;
      if (steady_ < (octave ? OCTAVE_STEADY : STEADY))
        return;
      shown_ = {true, true, false, {nearest}, (written - nearest) * 100};
    }
    steady_ = 0;
    shown_.cents += 0.3f * ((written - shown_.note.number) * 100 - shown_.cents);
    shown_.in_tune = std::fabs(shown_.cents) <= in_tune_cents_ + (shown_.in_tune ? LEEWAY : 0);
  }

  float in_tune_cents_;
  int16_t sound_[KEPT] = {}, latest_[PitchFinder::NEEDED];
  std::atomic<uint32_t> heard_{0};
  uint32_t listened_ = 0, steps_missed_ = 0;
  PitchFinder finder_;
  Shown shown_;
  float hz_ = 0;
  int next_ = 0, steady_ = 0, peak_ = 0;
  uint32_t silent_ = FORGOTTEN;
};

}  // namespace tuner
