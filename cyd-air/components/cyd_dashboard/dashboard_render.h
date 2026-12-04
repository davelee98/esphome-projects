#pragma once

// Primitive renderer for the CYD air dashboard (docs/cyd-dashboard-specification.md
// sections 5 and 6). Plain C++17 with no ESPHome dependency, so the same code
// draws into a host test buffer and into the display's frame buffer.
//
// Everything is integer-positioned: solid rectangles, transparent 1-bpp
// bitmaps and native Terminus glyphs, each in one solid colour. Nothing
// allocates while drawing.

#include <cstddef>
#include <cstdint>

#include "color.h"
#include "dashboard_assets.h"
#include "dashboard_model.h"

namespace esphome::cyd_dashboard {

// A pixel sink. put_pixel is only ever called with 0 <= x < width and
// 0 <= y < height: every primitive clips first.
struct Raster {
  void *context;
  void (*put_pixel)(void *context, int x, int y, Rgb color);
  int width;
  int height;
};

// Half-open rectangle (x, y, w, h). Non-positive sizes draw nothing.
void fill_rect(const Raster &r, int x, int y, int w, int h, Rgb color);
void hline(const Raster &r, int x, int y, int width, Rgb color);
// Transparent 1-bpp bitmap, MSB first, rows `stride` bytes apart: set bits
// are drawn in `foreground`, clear bits leave the canvas untouched.
void blit_1bpp(const Raster &r, int x, int y, int w, int h, const uint8_t *data, int stride, Rgb foreground);

// Decodes one UTF-8 code point from [*p, end) and advances *p. Malformed
// input yields U+FFFD and consumes one byte.
uint32_t utf8_next(const char **p, const char *end);
// Number of code points in a NUL-terminated UTF-8 string.
size_t utf8_length(const char *utf8);
const Glyph *find_glyph(const Font &font, uint32_t codepoint);
// Glyph used for a code point: the glyph itself, else '?', else nullptr
// (which draws nothing and advances by half the font size).
const Glyph *glyph_or_fallback(const Font &font, uint32_t codepoint);
// Sum of advances, in pixels.
int measure_text(const Font &font, const char *utf8);
// Draws from the pen position (x, top-of-text); returns the advance drawn.
int draw_text(const Raster &r, const Font &font, int x, int top, const char *utf8, Rgb foreground);
// Top of text whose ink is vertically centred on center_y.
int centered_top(const Font &font, const char *utf8, int center_y);

// ---- Fixed dashboard geometry (section 5) ----
static constexpr int CANVAS_WIDTH = 320;
static constexpr int CANVAS_HEIGHT = 170;
static constexpr int CELL_WIDTH = 154;
static constexpr int CELL_HEIGHT = 34;
static constexpr int BAR_WIDTH = 6;
static constexpr int HEADER_RULE_Y = 21;
// Header: 16 glyphs of 8 px from x = 4 end at 132, clear of the widest stamp
// ("SENSOR MISSING", 112 px, from x = 204).
static constexpr int TITLE_MAX_GLYPHS = 16;

struct CellLayout {
  Metric metric;
  int x, y;
  const char *label;
  int unit_left;  // the unit's left edge, from x: one edge per column, so units
                  // and the values before them line up down the column
};
// The eight cells in drawing order.
const CellLayout &cell_layout(size_t index);
const CellLayout &cell_layout_for(Metric metric);
// Left edge of a cell's unit, and the right edge of its value.
int unit_x(const CellLayout &c);
int value_right(const CellLayout &c);
// Pixels available to a metric's value (section 5.2).
int value_field_width(Metric metric);
// Drawn width of a value: PM and temperature tenths (".3") are 8 px, every
// other glyph 14 px.
int measure_value(Metric metric, const char *text);
// True if `text` fits that field.
bool value_fits(Metric metric, const char *text);

// How a cell is coloured (section 6).
struct CellColors {
  Rgb background;
  bool bar;  // draw the state bar
  Rgb bar_color, label, value;
};
CellColors colors_for(CellState state);

// Draws the whole page from a snapshot. Reads nothing else.
void draw_dashboard(const Raster &r, const Snapshot &snapshot);

}  // namespace esphome::cyd_dashboard
