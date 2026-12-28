#pragma once
// Draws the note twice: as a letter on a ball that settles into a ring, and on a staff.
#include "esphome/components/font/font.h"
#include "esphome/components/lvgl/lvgl_esphome.h"
#include "tuner.h"

inline tuner::Tuner tuner_app{TUNER_IN_TUNE_CENTS};

class TunerScreen {
 public:
  struct Parts {
    lv_obj_t *staff, *ring, *ball, *letter, *sign, *hint;
  };

  bool ready() const { return parts_.staff != nullptr; }

  void setup(const Parts &parts, esphome::font::Font *sign_font, esphome::font::Font *clef_font) {
    parts_ = parts;
    for (int line = 0; line < 5; line++)
      bar(LINE_LEFT, LINE_WIDTH, line * 2);
    lv_obj_t *clef = text(clef_font, "𝄞");
    lv_obj_align(clef, LV_ALIGN_LEFT_MID, LINE_LEFT + 2, 0);
    for (int i = 0; i < LEDGERS; i++)
      ledgers_[i] = bar(HEAD_LEFT - 9, HEAD_WIDTH + 18, 0);
    head_ = lv_obj_create(parts.staff);
    lv_obj_remove_style_all(head_);
    lv_obj_set_size(head_, HEAD_WIDTH, STEP * 2 - 2);
    lv_obj_set_style_radius(head_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(head_, LV_OPA_COVER, 0);
    sign_ = text(sign_font, "");
    show({});
  }

  void show(const tuner::Tuner::Shown &shown) {
    set_hidden(parts_.hint, shown.any);
    for (lv_obj_t *part : {parts_.ball, head_, sign_})
      set_hidden(part, !shown.any);
    if (!shown.any) {
      for (lv_obj_t *ledger : ledgers_)
        set_hidden(ledger, true);
      lv_obj_set_style_border_color(parts_.ring, lv_color_hex(WAITING), 0);
      return;
    }
    const lv_color_t ink = lv_color_hex(shown.playing ? 0xFFFFFF : RESTING);
    // In tune, the ball turns solid. Brightness and place carry it all, never color.
    lv_obj_set_style_bg_color(parts_.ball, lv_color_hex(shown.in_tune ? 0xFFFFFF : 0), 0);
    lv_obj_set_style_border_color(parts_.ball, ink, 0);
    lv_obj_set_style_border_color(parts_.ring, shown.in_tune ? lv_color_white() : lv_color_hex(WAITING), 0);
    lv_obj_set_y(parts_.ball, -std::clamp(shown.cents, -50.0f, 50.0f) * TRAVEL / 50);
    const lv_color_t letter = shown.in_tune ? lv_color_black() : ink;
    lv_obj_set_style_text_color(parts_.letter, letter, 0);
    lv_obj_set_style_text_color(parts_.sign, letter, 0);
    lv_obj_set_style_bg_color(head_, ink, 0);
    lv_obj_set_style_text_color(sign_, ink, 0);
    if (shown.note.number != number_) {
      number_ = shown.note.number;
      place(shown.note);
    }
    for (int i = 0; i < LEDGERS; i++)
      set_hidden(ledgers_[i], i >= ledger_count_);
  }

 protected:
  static constexpr int STEP = 11;  // from a line to the space next to it
  static constexpr int LINE_LEFT = 4, LINE_WIDTH = 160, HEAD_LEFT = 122, HEAD_WIDTH = 28;
  static constexpr int LEDGERS = 5, SIGN_UP = 20;
  static constexpr int TRAVEL = 80;  // how far half a semitone moves the ball
  static constexpr uint32_t RESTING = 0x707070, WAITING = 0x808080;

  // Below the middle of the staff, for a number of lines and spaces above its bottom line.
  static int down(int staff_step) { return (4 - staff_step) * STEP; }

  static void set_hidden(lv_obj_t *part, bool hidden) {
    if (lv_obj_is_hidden(part) != hidden)
      lv_obj_set_hidden(part, hidden);
  }

  void place(const tuner::Note &note) {
    static const char *const SIGNS[] = {"♭", "", "♯"};
    const char letter[] = {note.letter(), 0}, *sign = SIGNS[note.accidental() + 1];
    lv_label_set_text(parts_.letter, letter);
    lv_label_set_text(parts_.sign, sign);
    set_hidden(parts_.sign, note.accidental() == 0);
    const int at = note.staff_step();
    lv_obj_align(head_, LV_ALIGN_LEFT_MID, HEAD_LEFT, down(at));
    lv_label_set_text(sign_, sign);
    lv_obj_align(sign_, LV_ALIGN_LEFT_MID, HEAD_LEFT - 32, down(at) - SIGN_UP);
    ledger_count_ = 0;
    for (int line = -2; line >= at && ledger_count_ < LEDGERS; line -= 2)
      lv_obj_align(ledgers_[ledger_count_++], LV_ALIGN_LEFT_MID, HEAD_LEFT - 9, down(line));
    for (int line = 10; line <= at && ledger_count_ < LEDGERS; line += 2)
      lv_obj_align(ledgers_[ledger_count_++], LV_ALIGN_LEFT_MID, HEAD_LEFT - 9, down(line));
  }

  lv_obj_t *bar(int left, int width, int staff_step) {
    lv_obj_t *made = lv_obj_create(parts_.staff);
    lv_obj_remove_style_all(made);
    lv_obj_set_size(made, width, 2);
    lv_obj_set_style_bg_color(made, lv_color_hex(0xB0B0B0), 0);
    lv_obj_set_style_bg_opa(made, LV_OPA_COVER, 0);
    lv_obj_align(made, LV_ALIGN_LEFT_MID, left, down(staff_step));
    return made;
  }

  lv_obj_t *text(esphome::font::Font *font, const char *words) {
    lv_obj_t *made = lv_label_create(parts_.staff);
    lv_obj_set_style_text_font(made, font->get_lv_font(), 0);
    lv_obj_set_style_text_color(made, lv_color_hex(0xB0B0B0), 0);
    lv_obj_set_style_pad_ver(made, 20, 0);  // some of these signs reach past their font's line
    lv_label_set_text(made, words);
    return made;
  }

  Parts parts_{};
  lv_obj_t *head_ = nullptr, *sign_ = nullptr, *ledgers_[LEDGERS] = {};
  int number_ = -1, ledger_count_ = 0;
};
