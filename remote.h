#pragma once
#include <cmath>
#include <cstdint>
#include <string>

#ifdef USE_HOST
constexpr int PLAYER_COUNT = 2;  // the desktop preview's sample players
#else
constexpr int PLAYER_COUNT = 1;  // the entries in packages/players.yaml
#endif

// Bits of Home Assistant's MediaPlayerEntityFeature.
enum Feature : uint32_t {
  PAUSE = 1,
  VOLUME_SET = 4,
  PREVIOUS_TRACK = 16,
  NEXT_TRACK = 32,
  TURN_ON = 128,
  TURN_OFF = 256,
  PLAY = 16384,
};

struct Player {
  std::string entity;
  std::string name;
  std::string state;
  std::string title;
  std::string artist;
  float volume{NAN};
  uint32_t features{0};
  std::string volume_remote;  // takes the volume buttons; empty when the player has the ring instead
  bool volume_remote_on{false};

  bool supports(uint32_t wanted) const { return (features & wanted) != 0; }
  bool reachable() const { return !state.empty() && state != "unavailable" && state != "unknown" && state != "None"; }
  bool is_off() const { return state == "off"; }
  bool is_on() const { return reachable() && !is_off(); }
  bool playing() const { return state == "playing" || state == "buffering"; }
  bool has_media() const { return playing() || state == "paused"; }

  bool can_play_pause() const { return is_on() && supports(PAUSE | PLAY); }
  bool can_skip_back() const { return is_on() && supports(PREVIOUS_TRACK); }
  bool can_skip_ahead() const { return is_on() && supports(NEXT_TRACK); }
  bool can_step_volume() const { return !volume_remote.empty() && volume_remote_on; }
  bool can_set_volume() const { return volume_remote.empty() && is_on() && supports(VOLUME_SET) && !std::isnan(volume); }
  bool can_toggle_power() const { return (is_off() && supports(TURN_ON)) || (is_on() && supports(TURN_OFF)); }

  // What the middle button does on a tap; empty when it does nothing.
  const char *tap_action() const {
    if (is_off())
      return supports(TURN_ON) ? "media_player.turn_on" : "";
    return can_play_pause() ? "media_player.media_play_pause" : "";
  }
  const char *hold_action() const {
    if (!can_toggle_power())
      return "";
    return is_off() ? "media_player.turn_on" : "media_player.turn_off";
  }

  // Until Home Assistant sends a name, the entity ID shows which player is missing or misspelled.
  const std::string &label() const { return name.empty() ? entity : name; }
  std::string headline() const {
    if (state.empty())
      return "Not found";
    if (!reachable())
      return "Unavailable";
    if (is_off())
      return "Off";
    if (!has_media())
      return "Nothing playing";
    // A Cast app can start playing well before it reports the song.
    if (title.empty())
      return playing() ? "Playing" : "Paused";
    return title;
  }
  std::string subline() const { return has_media() ? artist : ""; }
};

inline Player players[PLAYER_COUNT];

// Home Assistant sends "None" for an attribute that has gone away.
inline std::string text_or_empty(const std::string &value) { return value == "None" ? "" : value; }
