#pragma once

// Colours of the CYD air dashboard (docs/cyd-dashboard-specification.md
// section 6). Plain C++17, no ESPHome dependency, so the host renderer and
// the device draw the same values.
//
// Colours are written as 24-bit RGB and quantised to the panel's RGB565
// (rgb565_quantize) wherever an exact match with the panel matters: the host
// renders apply it so a PNG shows what the LCD shows.

#include <cstdint>

namespace esphome::cyd_dashboard {

struct Rgb {
  uint8_t r, g, b;
  constexpr bool operator==(const Rgb &o) const { return r == o.r && g == o.g && b == o.b; }
  constexpr bool operator!=(const Rgb &o) const { return !(*this == o); }
};

constexpr Rgb rgb_hex(uint32_t hex) {
  return Rgb{static_cast<uint8_t>((hex >> 16) & 0xFF), static_cast<uint8_t>((hex >> 8) & 0xFF),
             static_cast<uint8_t>(hex & 0xFF)};
}

// 5-6-5 bits, the way the ST7789 stores them.
constexpr uint16_t rgb565(Rgb c) {
  return static_cast<uint16_t>(((c.r & 0xF8) << 8) | ((c.g & 0xFC) << 3) | (c.b >> 3));
}

// What the panel shows for a colour: RGB565 expanded back to 8 bits per
// channel (high bits repeated into the low ones).
constexpr Rgb rgb565_quantize(Rgb c) {
  return Rgb{static_cast<uint8_t>((c.r & 0xF8) | (c.r >> 5)), static_cast<uint8_t>((c.g & 0xFC) | (c.g >> 6)),
             static_cast<uint8_t>((c.b & 0xF8) | (c.b >> 5))};
}

// ---- Palette (section 6) ----
namespace palette {
constexpr Rgb BACKGROUND = rgb_hex(0x000000);   // page; blends with the bezel
constexpr Rgb CELL = rgb_hex(0x15181C);         // every cell but a HIGH one
constexpr Rgb RULE = rgb_hex(0x3C4043);         // header rule
constexpr Rgb TITLE = rgb_hex(0xFFFFFF);
constexpr Rgb STAMP = rgb_hex(0x9AA0A6);
constexpr Rgb ALERT = rgb_hex(0xFF5252);        // SENSOR MISSING / SENSOR ERROR
constexpr Rgb LABEL = rgb_hex(0x9AA0A6);
constexpr Rgb VALUE = rgb_hex(0xFFFFFF);
constexpr Rgb GREEN = rgb_hex(0x34C759);        // NORMAL bar
constexpr Rgb AMBER = rgb_hex(0xFFB020);        // ELEVATED bar and value; FAULT / OVERFLOW value
constexpr Rgb RED = rgb_hex(0xC62828);          // HIGH cell fill
constexpr Rgb HIGH_LABEL = rgb_hex(0xFFD7D7);   // label on the red fill
constexpr Rgb FAULT_BAR = rgb_hex(0x5F6368);    // FAULT / OVERFLOW bar
constexpr Rgb PLACEHOLDER = rgb_hex(0x6B7075);  // "--" while starting or unbound
}  // namespace palette

}  // namespace esphome::cyd_dashboard
