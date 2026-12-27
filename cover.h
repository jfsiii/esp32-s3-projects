#pragma once
#include <cctype>
#include <cstdint>
#include <string>
#include "esphome/components/json/json_util.h"
#include "picture_loader.h"

inline std::string cover_song;       // the search for the song on screen; empty when there is none
inline std::string cover_artist;     // its artist
inline std::string cover_requested;  // the search the latest cover belongs to

inline std::string url_escape(const std::string &text) {
  static const char HEX_DIGITS[] = "0123456789ABCDEF";
  std::string escaped;
  for (const unsigned char byte : text) {
    if (std::isalnum(byte)) {
      escaped += (char) byte;
    } else {
      escaped += '%';
      escaped += HEX_DIGITS[byte >> 4];
      escaped += HEX_DIGITS[byte & 15];
    }
  }
  return escaped;
}

// "Mary Mary" also matches "Mary Mary & Friends", because services credit guests differently.
inline bool same_artist(std::string wanted, std::string found) {
  for (auto *name : {&wanted, &found})
    for (char &letter : *name) letter = (char) std::tolower((unsigned char) letter);
  if (wanted.empty() || found.empty())
    return false;
  return wanted.find(found) != std::string::npos || found.find(wanted) != std::string::npos;
}

// The first result by the right artist, at the screen's size; empty when there is none.
inline std::string pick_cover(const std::string &body, const std::string &artist) {
  std::string url;
  esphome::json::parse_json(body, [&](JsonObject root) -> bool {
    for (JsonObject result : root["results"].as<JsonArray>()) {
      const std::string found = result["artistName"] | "";
      const std::string small = result["artworkUrl100"] | "";
      const size_t size = small.rfind("100x100");
      if (!same_artist(artist, found) || size == std::string::npos)
        continue;
      url = small;
      url.replace(size, 7, "466x466");
      break;
    }
    return true;
  });
  return url;
}

// Darkens an RGB565 picture to about 30%, so white text stays readable over it. Done once per
// cover, because blending a dark layer on every redraw would slow the whole screen.
inline void dim(const uint8_t *data, size_t pixel_count) {
  auto *pixels = reinterpret_cast<uint16_t *>(const_cast<uint8_t *>(data));
  for (size_t i = 0; i < pixel_count; i++)
    pixels[i] = ((pixels[i] >> 2) & 0x39E7) + ((pixels[i] >> 4) & 0x0861);
}

inline PictureLoader cover_loader;
