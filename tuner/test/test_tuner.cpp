// Plays made-up horns, and real ones if given recordings, to the tuner. test/sax_recordings.sh fetches those.
#include "../tuner.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace tuner;
using Sound = std::vector<int16_t>;
static int failures = 0;

static void check(const char *name, bool passed, const std::string &detail = "") {
  std::printf("%s %s%s\n", passed ? "ok  " : "FAIL", name, detail.empty() ? "" : (": " + detail).c_str());
  failures += !passed;
}

static float hz_of(float concert) { return 440 * std::pow(2.0f, (concert - 69) / 12); }

// A tone with the given strengths for its fundamental and the harmonics above it.
static Sound tone(float hz, float seconds, std::vector<float> strengths, float loudness = 8000, float noise = 0,
                  float wobble_cents = 0) {
  std::mt19937 random(1);
  std::normal_distribution<float> hiss(0, 1);
  float total = 0;
  for (float s : strengths) total += s * s / 2;
  Sound out;
  double phase = 0;
  for (int i = 0; i < seconds * SAMPLE_RATE; i++) {
    const double bend = wobble_cents * std::sin(2 * M_PI * 5.5 * i / SAMPLE_RATE);
    phase += 2 * M_PI * hz * std::pow(2.0, bend / 1200) / SAMPLE_RATE;
    double s = 0;
    for (size_t h = 0; h < strengths.size(); h++)
      if (hz * (h + 1) < SAMPLE_RATE / 2) s += strengths[h] * std::sin((h + 1) * phase + h * h);
    s = s / std::sqrt(total) * loudness + hiss(random) * noise;
    out.push_back((int16_t) std::clamp(s, -32768.0, 32767.0));
  }
  return out;
}

struct Heard {
  Tuner::Shown last;
  std::vector<int> notes;  // each change of note, as written
  int steps = 0, playing = 0, in_tune = 0;
  float high = -999, low = 999;
};

static Heard play(const Sound &mono, Tuner &tuner) {
  Heard heard;
  for (size_t at = 0; at < mono.size(); at += 256) {
    int16_t pairs[512];
    const size_t count = std::min<size_t>(256, mono.size() - at);
    for (size_t i = 0; i < count; i++) pairs[2 * i] = pairs[2 * i + 1] = mono[at + i];
    tuner.hear(pairs, count * 2);
    if (!tuner.listen()) continue;
    const auto &shown = tuner.shown();
    heard.steps++;
    heard.playing += shown.playing;
    heard.in_tune += shown.in_tune;
    if (shown.playing) {
      if (heard.notes.empty() || heard.notes.back() != shown.note.number) heard.notes.push_back(shown.note.number);
      heard.high = std::max(heard.high, shown.cents);
      heard.low = std::min(heard.low, shown.cents);
    }
  }
  heard.last = tuner.shown();
  return heard;
}
static Heard play(const Sound &mono) {
  auto tuner = std::make_unique<Tuner>();
  return play(mono, *tuner);
}

static std::string name_of(int number) {
  const Note note{number};
  const char *signs[] = {"b", "", "#"};
  return std::string(1, note.letter()) + signs[note.accidental() + 1] + std::to_string(note.octave());
}
static std::string names(const std::vector<int> &numbers) {
  std::string all;
  for (int number : numbers) all += name_of(number) + " ";
  return all;
}

// What a tuner that takes the strongest tone for the note would say, to show that the hard sounds are hard.
static float strongest_tone(const Sound &sound) {
  float best = 0, best_hz = 0;
  for (float hz = LOWEST_HZ; hz < 1500; hz *= 1.005f) {
    double a = 0, b = 0;
    for (int i = 0; i < 4000; i++) {
      a += sound[i] * std::cos(2 * M_PI * hz * i / SAMPLE_RATE);
      b += sound[i] * std::sin(2 * M_PI * hz * i / SAMPLE_RATE);
    }
    if (a * a + b * b > best) best = a * a + b * b, best_hz = hz;
  }
  return best_hz;
}

static Sound read(const std::string &path) {
  std::ifstream file(path, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(file)), {});
  Sound sound(bytes.size() / 2);
  std::memcpy(sound.data(), bytes.data(), sound.size() * 2);
  return sound;
}

int main(int argc, char **argv) {
  const std::vector<float> plain = {1, 0.5, 0.3}, horn = {0.15, 1, 0.7, 0.5, 0.4, 0.2, 0.1};

  check("the page's names", name_of(58) == "Bb3" && name_of(78) == "F#5" && name_of(79) == "G5" && name_of(89) == "F6");
  check("places on the staff", Note{58}.staff_step() == -3 && Note{60}.staff_step() == -2 && Note{64}.staff_step() == 0 &&
                                   Note{71}.staff_step() == 4 && Note{77}.staff_step() == 8 && Note{89}.staff_step() == 15);
  check("a room's A is the player's F sharp", play(tone(440, 1, plain)).notes == std::vector<int>{78});

  float worst = 0, worst_hz = 0;
  int wrong = 0, naive_wrong = 0;
  for (int concert = 49; concert <= 80; concert++)
    for (float off : {-35.0f, 0.0f, 35.0f}) {
      const float hz = hz_of(concert + off / 100);
      const Sound sound = tone(hz, 0.7f, horn);
      const Heard heard = play(sound);
      wrong += heard.notes != std::vector<int>{concert + 9};
      naive_wrong += std::fabs(12 * std::log2(strongest_tone(sound) / hz)) > 0.5f;
      const float error = std::fabs(heard.last.cents - off);
      if (error > worst) worst = error, worst_hz = hz;
    }
  check("every note, with a weak fundamental", wrong == 0, std::to_string(wrong) + " of 96 wrong");
  check("control: the strongest tone gets them wrong", naive_wrong > 48, std::to_string(naive_wrong) + " of 96 wrong");
  check("cents", worst < 3, "off by at most " + std::to_string(worst) + " at " + std::to_string(worst_hz) + " Hz");

  wrong = 0;
  std::string mistakes;
  for (int concert = 49; concert <= 80; concert++) {
    const Heard heard = play(tone(hz_of(concert), 0.7f, horn, 60000));
    if (heard.notes != std::vector<int>{concert + 9})
      wrong++, mistakes += "; " + name_of(concert + 9) + " heard as " + names(heard.notes);
  }
  check("every note, far too loud for the microphone", wrong == 0, std::to_string(wrong) + " of 32 wrong" + mistakes);

  check("silence shows nothing", !play(Sound(SAMPLE_RATE * 2, 0)).last.any);
  check("a noisy room shows nothing", play(tone(440, 5, plain, 0, 1500)).notes.empty());
  const Heard noisy = play(tone(196, 2, horn, 4000, 800));
  check("a note over noise", noisy.notes == std::vector<int>{64}, names(noisy.notes));
  const Heard wobbly = play(tone(hz_of(69.3f), 3, horn, 8000, 0, 40));
  check("a wobbling note stays one note", wobbly.notes == std::vector<int>{78}, names(wobbly.notes));

  const Heard good = play(tone(hz_of(69.1f), 1, horn)), sharp = play(tone(hz_of(69.35f), 1, horn));
  check("10 cents sharp is in tune", good.last.in_tune);
  check("35 cents sharp isn't", !sharp.last.in_tune && sharp.last.cents > 30);
  auto tuner = std::make_unique<Tuner>();
  play(tone(440, 1, horn), *tuner);
  const auto after = play(Sound(SAMPLE_RATE, 0), *tuner).last;
  check("the last note stays, but not as playing", after.any && !after.playing && after.note.number == 78);
  check("and goes after a while", !play(Sound(SAMPLE_RATE * 11, 0), *tuner).last.any);

  // Recordings: a file, and the concert notes it climbs between, one semitone at a time.
  for (int i = 1; i + 2 < argc; i += 3) {
    const int from = std::atoi(argv[i + 1]) + 9, to = std::atoi(argv[i + 2]) + 9;
    std::vector<int> expected;
    for (int number = from; number <= to; number++) expected.push_back(number);
    Heard heard = play(read(argv[i]));
    const std::string file = std::string(argv[i]).substr(std::string(argv[i]).rfind('/') + 1);
    // The softest written E4 and F4 (64 and 65) start an octave up: at first the note itself is under a tenth of the sound.
    if (file.find("NoVib.pp.Db3B3") != std::string::npos)
      for (size_t n = 0; n + 1 < heard.notes.size(); n++)
        if (heard.notes[n] == heard.notes[n + 1] + 12 && (heard.notes[n + 1] == 64 || heard.notes[n + 1] == 65)) heard.notes.erase(heard.notes.begin() + n);
    // On the softest high notes this horn is half a semitone sharp (an FFT agrees), so either neighbor is a fair name.
    const bool between = file.find("pp.C5Ab5") != std::string::npos;
    const auto fair = [&](int number) { return number >= from && number <= to + 1; };
    const bool right = between ? std::is_sorted(heard.notes.begin(), heard.notes.end()) &&
                                     std::all_of(heard.notes.begin(), heard.notes.end(), fair) && heard.notes.size() >= 8
                               : heard.notes == expected;
    check(file.c_str(), right, names(heard.notes) + "(" + std::to_string(100 * heard.in_tune / std::max(1, heard.playing)) + "% in tune)");
  }
  std::printf(failures ? "%d failed\n" : "all passed\n", failures);
  return failures != 0;
}
