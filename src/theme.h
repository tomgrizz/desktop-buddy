// Colour palette (RGB565). Light: pale water, dark ink.
#pragma once
#include <stdint.h>

namespace theme {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

constexpr uint16_t BG = rgb(236, 244, 248);
constexpr uint16_t PANEL = rgb(212, 226, 236);     // buttons, dividers
constexpr uint16_t PANEL_HI = rgb(194, 211, 224);  // bar tracks, outlines
constexpr uint16_t TEXT = rgb(24, 32, 46);
constexpr uint16_t TEXT_DIM = rgb(98, 114, 132);
constexpr uint16_t GREEN = rgb(30, 170, 96);
constexpr uint16_t AMBER = rgb(228, 136, 12);
constexpr uint16_t RED = rgb(222, 60, 60);
constexpr uint16_t BLUE = rgb(48, 120, 236);

}  // namespace theme
