#include "dashboard_render.h"

#include <cmath>
#include <cstring>

namespace esphome::cyd_dashboard {

// ---- Primitives ----

void fill_rect(const Raster &r, int x, int y, int w, int h, Rgb color) {
  if (w <= 0 || h <= 0)
    return;
  // Clip in 64-bit so huge sizes cannot overflow.
  long long x0 = x, y0 = y, x1 = (long long) x + w, y1 = (long long) y + h;
  if (x0 < 0)
    x0 = 0;
  if (y0 < 0)
    y0 = 0;
  if (x1 > r.width)
    x1 = r.width;
  if (y1 > r.height)
    y1 = r.height;
  for (long long py = y0; py < y1; py++)
    for (long long px = x0; px < x1; px++)
      r.put_pixel(r.context, (int) px, (int) py, color);
}

void hline(const Raster &r, int x, int y, int width, Rgb color) { fill_rect(r, x, y, width, 1, color); }

void blit_1bpp(const Raster &r, int x, int y, int w, int h, const uint8_t *data, int stride, Rgb foreground) {
  if (w <= 0 || h <= 0 || data == nullptr || stride < (w + 7) / 8)
    return;
  // Clip the source window, so a bitmap cut at the left edge still starts at
  // the right source column.
  int col0 = x < 0 ? -x : 0;
  int row0 = y < 0 ? -y : 0;
  int col1 = w, row1 = h;
  if ((long long) x + col1 > r.width)
    col1 = r.width - x;
  if ((long long) y + row1 > r.height)
    row1 = r.height - y;
  for (int row = row0; row < row1; row++) {
    const uint8_t *line = data + (size_t) row * stride;
    for (int col = col0; col < col1; col++) {
      if (line[col >> 3] & (0x80u >> (col & 7)))
        r.put_pixel(r.context, x + col, y + row, foreground);
    }
  }
}

// ---- Text ----

uint32_t utf8_next(const char **p, const char *end) {
  const auto *s = reinterpret_cast<const uint8_t *>(*p);
  const auto *e = reinterpret_cast<const uint8_t *>(end);
  if (s >= e)
    return 0;
  uint8_t b0 = s[0];
  int len;
  uint32_t cp;
  if (b0 < 0x80) {
    *p += 1;
    return b0;
  } else if ((b0 & 0xE0) == 0xC0) {
    len = 2;
    cp = b0 & 0x1F;
  } else if ((b0 & 0xF0) == 0xE0) {
    len = 3;
    cp = b0 & 0x0F;
  } else if ((b0 & 0xF8) == 0xF0) {
    len = 4;
    cp = b0 & 0x07;
  } else {
    *p += 1;
    return 0xFFFD;
  }
  if (e - s < len) {
    *p += 1;
    return 0xFFFD;
  }
  for (int i = 1; i < len; i++) {
    if ((s[i] & 0xC0) != 0x80) {
      *p += 1;
      return 0xFFFD;
    }
    cp = (cp << 6) | (s[i] & 0x3F);
  }
  // Reject overlong forms, surrogates and out-of-range values.
  static const uint32_t MIN[5] = {0, 0, 0x80, 0x800, 0x10000};
  if (cp < MIN[len] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
    *p += 1;
    return 0xFFFD;
  }
  *p += len;
  return cp;
}

size_t utf8_length(const char *utf8) {
  if (utf8 == nullptr)
    return 0;
  const char *p = utf8, *end = utf8 + strlen(utf8);
  size_t n = 0;
  while (p < end) {
    utf8_next(&p, end);
    n++;
  }
  return n;
}

const Glyph *find_glyph(const Font &font, uint32_t codepoint) {
  // Glyphs are sorted by code point.
  int lo = 0, hi = (int) font.glyph_count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    uint32_t c = font.glyphs[mid].codepoint;
    if (c == codepoint)
      return &font.glyphs[mid];
    if (c < codepoint)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  return nullptr;
}

const Glyph *glyph_or_fallback(const Font &font, uint32_t codepoint) {
  const Glyph *g = find_glyph(font, codepoint);
  return g != nullptr ? g : find_glyph(font, '?');
}

static int advance_of(const Font &font, const Glyph *g) { return g != nullptr ? g->advance : font.size / 2; }

int measure_text(const Font &font, const char *utf8) {
  if (utf8 == nullptr)
    return 0;
  const char *p = utf8, *end = utf8 + strlen(utf8);
  int width = 0;
  while (p < end)
    width += advance_of(font, glyph_or_fallback(font, utf8_next(&p, end)));
  return width;
}

int draw_text(const Raster &r, const Font &font, int x, int top, const char *utf8, Rgb foreground) {
  if (utf8 == nullptr)
    return 0;
  const char *p = utf8, *end = utf8 + strlen(utf8);
  int pen = x;
  while (p < end) {
    const Glyph *g = glyph_or_fallback(font, utf8_next(&p, end));
    if (g != nullptr) {
      blit_1bpp(r, pen + g->left, top + font.baseline + g->top, g->width, g->height, font.bitmap + g->offset,
                (g->width + 7) / 8, foreground);
    }
    pen += advance_of(font, g);
  }
  return pen - x;
}

int centered_top(const Font &font, const char *utf8, int center_y) {
  int top_bearing = 0, bottom_bearing = 0;
  bool any = false;
  if (utf8 != nullptr) {
    const char *p = utf8, *end = utf8 + strlen(utf8);
    while (p < end) {
      const Glyph *g = glyph_or_fallback(font, utf8_next(&p, end));
      if (g == nullptr)
        continue;
      int t = g->top, b = g->top + g->height;
      if (!any || t < top_bearing)
        top_bearing = t;
      if (!any || b > bottom_bearing)
        bottom_bearing = b;
      any = true;
    }
  }
  if (!any)
    return center_y - font.size / 2;
  return (int) std::lround(center_y - font.baseline - (top_bearing + bottom_bearing) / 2.0);
}

// ---- Layout (section 5) ----

// Drawing order: row by row, left then right. Columns at x = 4 and 162
// (4 + 154 + 4 + 154 + 4 = 320); rows at y = 24 + 36 n (34 px, 2 px gaps).
// Units start on one edge per column: x + 116 on the left (the 30 px PM
// sprite ends at x + 146), x + 122 on the right ("ppm" / "idx" end there).
// Values end 6 px before it, so the left column's decimal points and the
// right column's last digits line up.
static constexpr int UNIT_LEFT_PM = 116;
static constexpr int UNIT_LEFT_INDEX = 122;
static const CellLayout CELLS[METRIC_COUNT] = {
    {Metric::PM2_5, 4, 24, "PM2.5", UNIT_LEFT_PM}, {Metric::CO2, 162, 24, "CO2", UNIT_LEFT_INDEX},
    {Metric::PM10, 4, 60, "PM10", UNIT_LEFT_PM},   {Metric::VOC, 162, 60, "VOC", UNIT_LEFT_INDEX},
    {Metric::PM1, 4, 96, "PM1", UNIT_LEFT_PM},     {Metric::NOX, 162, 96, "NOx", UNIT_LEFT_INDEX},
    {Metric::TEMP, 4, 132, "TEMP", UNIT_LEFT_PM},  {Metric::HUM, 162, 132, "HUM", UNIT_LEFT_INDEX},
};

static constexpr int LABEL_X = 8;      // label origin, from the cell's left edge
static constexpr int UNIT_GAP = 6;     // value advance box to unit
static constexpr int LABEL_GAP = 4;    // label advance box to value advance box, minimum
static constexpr int HEADER_TOP = 3;   // 16 px text: caps 5..14, descenders to 18; rule at 21
static constexpr int HEADER_LEFT = 4;
static constexpr int HEADER_RIGHT = 316;
// Rows of the PM sprite above its baseline: ter-u12n's ascent (its glyph
// boxes are whole cells, so the sprite starts at the top of one).
static constexpr int PM_UNITS_ASCENT = 10;

const CellLayout &cell_layout(size_t index) { return CELLS[index < METRIC_COUNT ? index : 0]; }

const CellLayout &cell_layout_for(Metric metric) {
  for (const auto &c : CELLS)
    if (c.metric == metric)
      return c;
  return CELLS[0];
}

int unit_x(const CellLayout &c) { return c.x + c.unit_left; }
int value_right(const CellLayout &c) { return unit_x(c) - UNIT_GAP; }

int value_field_width(Metric metric) {
  const CellLayout &c = cell_layout_for(metric);
  int label_end = c.x + LABEL_X + measure_text(FONT_TEXT14, c.label);
  return value_right(c) - (label_end + LABEL_GAP);
}

static bool is_pm(Metric m) { return m == Metric::PM2_5 || m == Metric::PM10 || m == Metric::PM1; }

// PM and temperature draw their decimal point and tenths in the 16 px font
// on the 28 px baseline, so "12.3" is barely wider than "12". Returns the
// '.', or nullptr when the whole value is drawn at 28 px.
static const char *small_fraction(Metric metric, const char *text) {
  bool small = is_pm(metric) || metric == Metric::TEMP;
  return small && text != nullptr ? strchr(text, '.') : nullptr;
}

// The digits before `point`, truncated to fit `out`.
static void copy_whole(const char *text, const char *point, char *out, size_t size) {
  size_t n = (size_t) (point - text);
  if (n >= size)
    n = size - 1;
  memcpy(out, text, n);
  out[n] = '\0';
}

int measure_value(Metric metric, const char *text) {
  const char *point = small_fraction(metric, text);
  if (point == nullptr)
    return measure_text(FONT_BOLD28, text);
  char whole[16];
  copy_whole(text, point, whole, sizeof(whole));
  return measure_text(FONT_BOLD28, whole) + measure_text(FONT_TEXT16, point);
}

bool value_fits(Metric metric, const char *text) { return measure_value(metric, text) <= value_field_width(metric); }

// ---- Page (section 6) ----

CellColors colors_for(CellState state) {
  using namespace palette;
  switch (state) {
    case CellState::NORMAL:
      return {CELL, true, GREEN, LABEL, VALUE};
    case CellState::ELEVATED:
      return {CELL, true, AMBER, LABEL, AMBER};
    case CellState::HIGH:
      return {RED, false, RED, HIGH_LABEL, VALUE};
    case CellState::FAULT:
    case CellState::OVERFLOW:
      return {CELL, true, FAULT_BAR, LABEL, AMBER};
    case CellState::PLACEHOLDER:
    default:
      return {CELL, false, CELL, LABEL, PLACEHOLDER};
  }
}

static const char *text_unit(Metric m, bool fahrenheit) {
  switch (m) {
    case Metric::TEMP:
      return fahrenheit ? "\xC2\xB0" "F" : "\xC2\xB0" "C";
    case Metric::CO2:
      return "ppm";
    case Metric::VOC:
    case Metric::NOX:
      return "idx";
    case Metric::HUM:
      return "%";
    default:
      return nullptr;  // PM cells use the sprite
  }
}

// The title, shortened to 16 glyphs with "..." (section 5.1).
static void shorten_title(const char *title, char *out, size_t size) {
  out[0] = '\0';
  if (title == nullptr || size == 0)
    return;
  size_t glyphs = utf8_length(title);
  const char *p = title, *end = title + strlen(title);
  size_t keep = glyphs <= TITLE_MAX_GLYPHS ? glyphs : TITLE_MAX_GLYPHS - 3;
  for (size_t i = 0; i < keep && p < end; i++)
    utf8_next(&p, end);
  size_t bytes = (size_t) (p - title);
  if (bytes >= size)
    bytes = size - 1;
  memcpy(out, title, bytes);
  out[bytes] = '\0';
  if (glyphs > TITLE_MAX_GLYPHS && bytes + 3 < size)
    strcat(out, "...");
}

static void draw_cell(const Raster &r, const CellLayout &c, const Cell &cell, bool fahrenheit) {
  CellColors colors = colors_for(cell.state);
  fill_rect(r, c.x, c.y, CELL_WIDTH, CELL_HEIGHT, colors.background);
  if (colors.bar)
    fill_rect(r, c.x, c.y, BAR_WIDTH, CELL_HEIGHT, colors.bar_color);
  const int center_y = c.y + CELL_HEIGHT / 2;

  draw_text(r, FONT_TEXT14, c.x + LABEL_X, centered_top(FONT_TEXT14, c.label, center_y), c.label, colors.label);

  // The snapshot decided overflow already; never draw a value wider than its
  // field, whatever the caller passed.
  const char *value = cell.text;
  if (cell.state == CellState::OVERFLOW || !value_fits(c.metric, value))
    value = "----";
  int value_x = value_right(c) - measure_value(c.metric, value);
  const char *point = small_fraction(c.metric, value);
  if (point == nullptr) {
    draw_text(r, FONT_BOLD28, value_x, centered_top(FONT_BOLD28, value, center_y), value, colors.value);
  } else {
    // Centre on the large digits; the small ".3" shares their baseline.
    char whole[16];
    copy_whole(value, point, whole, sizeof(whole));
    int top = centered_top(FONT_BOLD28, whole, center_y);
    value_x += draw_text(r, FONT_BOLD28, value_x, top, whole, colors.value);
    draw_text(r, FONT_TEXT16, value_x, top + FONT_BOLD28.baseline - FONT_TEXT16.baseline, point, colors.value);
  }

  // Units sit on the value's baseline. Terminus glyph boxes are whole
  // character cells, so this baseline is the same for every value text.
  const int baseline = centered_top(FONT_BOLD28, "0", center_y) + FONT_BOLD28.baseline;
  int ux = unit_x(c);
  if (is_pm(c.metric)) {
    if (state_has_value(cell.state) || cell.state == CellState::OVERFLOW) {
      blit_1bpp(r, ux, baseline - PM_UNITS_ASCENT, SPRITE_PM_UNITS.width, SPRITE_PM_UNITS.height,
                SPRITE_PM_UNITS.data, SPRITE_PM_UNITS.stride, colors.value);
    }
  } else {
    const char *unit = text_unit(c.metric, fahrenheit);
    // Degree and percent read well at 16 px bold; "ppm" and "idx" need the
    // narrower 14 px face to fit their column.
    const Font &font = (c.metric == Metric::TEMP || c.metric == Metric::HUM) ? FONT_TEXT16 : FONT_TEXT14;
    draw_text(r, font, ux, baseline - font.baseline, unit, colors.value);
  }
}

void draw_dashboard(const Raster &r, const Snapshot &snapshot) {
  if (r.put_pixel == nullptr || r.width < CANVAS_WIDTH || r.height < CANVAS_HEIGHT)
    return;  // the fixed page needs the full 320 x 170 canvas
  fill_rect(r, 0, 0, CANVAS_WIDTH, CANVAS_HEIGHT, palette::BACKGROUND);

  char title[sizeof(snapshot.title) + 4];
  shorten_title(snapshot.title, title, sizeof(title));
  draw_text(r, FONT_TEXT16, HEADER_LEFT, HEADER_TOP, title, palette::TITLE);
  int stamp_w = measure_text(FONT_TEXT16, snapshot.stamp);
  // A sensor error replaces the stamp, in red: the one status word on the page.
  draw_text(r, FONT_TEXT16, HEADER_RIGHT - stamp_w, HEADER_TOP, snapshot.stamp,
            snapshot.stamp_alert ? palette::ALERT : palette::STAMP);
  hline(r, HEADER_LEFT, HEADER_RULE_Y, HEADER_RIGHT - HEADER_LEFT, palette::RULE);

  for (size_t i = 0; i < METRIC_COUNT; i++) {
    const CellLayout &c = cell_layout(i);
    draw_cell(r, c, snapshot.cells[metric_index(c.metric)], snapshot.fahrenheit);
  }
}

}  // namespace esphome::cyd_dashboard
