// Primitive renderer and page layout on the 320 x 170 RGB canvas (plan
// sections 5 and 6).

#include <cstdio>
#include <string>
#include <vector>

#include "../../components/cyd_dashboard/color.h"
#include "../../components/cyd_dashboard/dashboard_model.h"
#include "../../components/cyd_dashboard/dashboard_render.h"
#include "test_util.h"

using namespace esphome::cyd_dashboard;
namespace pal = esphome::cyd_dashboard::palette;

namespace {

// Neither colour is in the palette.
constexpr Rgb CANARY = {0xEE, 0x01, 0xEE};
constexpr Rgb UNDRAWN = {0x01, 0xAA, 0x02};

// A canvas with a canary margin all round; put_pixel outside the canvas is
// counted, and the margin must stay untouched. Pixels hold the colour as
// drawn (24-bit); quantisation happens only when writing the image.
struct Canvas {
  static constexpr int M = 16;
  int w, h;
  std::vector<Rgb> px;  // (w + 2M) x (h + 2M)
  int out_of_bounds{0};
  Canvas(int w_ = CANVAS_WIDTH, int h_ = CANVAS_HEIGHT) : w(w_), h(h_), px((w_ + 2 * M) * (h_ + 2 * M), CANARY) {
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++)
        at(x, y) = UNDRAWN;
  }
  Rgb &at(int x, int y) { return px[(y + M) * (w + 2 * M) + (x + M)]; }
  static void put(void *ctx, int x, int y, Rgb color) {
    auto *c = static_cast<Canvas *>(ctx);
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) {
      c->out_of_bounds++;
      return;
    }
    c->at(x, y) = color;
  }
  Raster raster() { return Raster{this, &Canvas::put, w, h}; }
  bool canary_intact() {
    for (int y = -M; y < h + M; y++)
      for (int x = -M; x < w + M; x++)
        if ((x < 0 || y < 0 || x >= w || y >= h) && at(x, y) != CANARY)
          return false;
    return true;
  }
  int count(int x0, int y0, int x1, int y1, Rgb color) {
    int n = 0;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++)
        if (at(x, y) == color)
          n++;
    return n;
  }
  // Pixels in the box that are neither of two colours.
  int count_other(int x0, int y0, int x1, int y1, Rgb a, Rgb b) {
    int n = 0;
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++)
        if (at(x, y) != a && at(x, y) != b)
          n++;
    return n;
  }
  // Leftmost / rightmost column, top / bottom row with a pixel of `color` in
  // a box, or -1.
  int leftmost(int x0, int y0, int x1, int y1, Rgb color) {
    for (int x = x0; x < x1; x++)
      for (int y = y0; y < y1; y++)
        if (at(x, y) == color)
          return x;
    return -1;
  }
  int rightmost(int x0, int y0, int x1, int y1, Rgb color) {
    for (int x = x1 - 1; x >= x0; x--)
      for (int y = y0; y < y1; y++)
        if (at(x, y) == color)
          return x;
    return -1;
  }
  int top_row(int x0, int y0, int x1, int y1, Rgb color) {
    for (int y = y0; y < y1; y++)
      for (int x = x0; x < x1; x++)
        if (at(x, y) == color)
          return y;
    return -1;
  }
  int bottom_row(int x0, int y0, int x1, int y1, Rgb color) {
    for (int y = y1 - 1; y >= y0; y--)
      for (int x = x0; x < x1; x++)
        if (at(x, y) == color)
          return y;
    return -1;
  }
  // RGB565-quantised, as the panel shows it; undrawn pixels in magenta.
  void write_ppm(const std::string &name) {
    if (host_test::output_dir().empty())
      return;
    std::string path = host_test::output_dir() + "/" + name + ".ppm";
    FILE *f = std::fopen(path.c_str(), "wb");
    if (f == nullptr)
      return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        Rgb c = at(x, y) == UNDRAWN ? Rgb{255, 0, 255} : rgb565_quantize(at(x, y));
        const uint8_t rgb[3] = {c.r, c.g, c.b};
        std::fwrite(rgb, 1, 3, f);
      }
    std::fclose(f);
  }
};

void set_cell(Snapshot &s, Metric m, CellState st, const char *text, float raw = 0) {
  Cell &c = s.cells[metric_index(m)];
  c.state = st;
  c.raw = raw;
  snprintf(c.text, sizeof(c.text), "%s", text);
}

Snapshot sample_snapshot() {
  Snapshot s{};
  snprintf(s.title, sizeof(s.title), "INDOOR AIR");
  snprintf(s.stamp, sizeof(s.stamp), "23 NOV 14:35");
  s.fahrenheit = false;
  set_cell(s, Metric::PM2_5, CellState::NORMAL, "8.2", 8.2f);
  set_cell(s, Metric::PM10, CellState::NORMAL, "12.4", 12.4f);
  set_cell(s, Metric::PM1, CellState::NORMAL, "5.1", 5.1f);
  set_cell(s, Metric::CO2, CellState::PLACEHOLDER, "--");
  set_cell(s, Metric::VOC, CellState::NORMAL, "125", 125);
  set_cell(s, Metric::NOX, CellState::NORMAL, "1", 1);
  set_cell(s, Metric::TEMP, CellState::NORMAL, "22.4", 22.4f);
  set_cell(s, Metric::HUM, CellState::NORMAL, "46", 46);
  return s;
}

const Metric SEN65_METRICS[] = {Metric::PM2_5, Metric::PM10, Metric::PM1, Metric::VOC,
                                Metric::NOX,   Metric::TEMP, Metric::HUM};

Canvas render(const Snapshot &s) {
  Canvas c;
  draw_dashboard(c.raster(), s);
  return c;
}

// Cell box of a metric.
struct Box {
  int x0, y0, x1, y1;
};
Box cell_box(Metric m) {
  const CellLayout &l = cell_layout_for(m);
  return {l.x, l.y, l.x + CELL_WIDTH, l.y + CELL_HEIGHT};
}

// Every cell is drawn inside its box, and its label, value and unit stay in
// their own columns: label ink before label end + 4, value ink inside
// [value_right - field, value_right), unit ink from unit_x to at most x + 146, and
// nothing in between but the cell's background (and bar).
void check_cell_columns(Canvas &c, const Snapshot &s) {
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    const CellLayout &l = cell_layout(i);
    const Cell &cell = s.cells[metric_index(l.metric)];
    CellColors col = colors_for(cell.state);
    int label_end = l.x + 8 + measure_text(FONT_TEXT14, l.label);
    int vr = value_right(l), ux = unit_x(l);
    int field_left = vr - value_field_width(l.metric);
    CHECK_EQ(field_left, label_end + 4);
    // Label ink only in [x + 8, label_end).
    CHECK_EQ(c.count(l.x + BAR_WIDTH, l.y, l.x + 8, l.y + CELL_HEIGHT, col.label), 0);
    CHECK(c.count(l.x + 8, l.y, label_end, l.y + CELL_HEIGHT, col.label) > 10);
    // Gaps: label to field, value to unit, unit to the cell's right edge.
    CHECK_EQ(c.count_other(label_end, l.y, field_left, l.y + CELL_HEIGHT, col.background, col.background), 0);
    CHECK_EQ(c.count_other(vr, l.y, ux, l.y + CELL_HEIGHT, col.background, col.background), 0);
    CHECK_EQ(c.count_other(l.x + 146, l.y, l.x + CELL_WIDTH, l.y + CELL_HEIGHT, col.background, col.background),
             0);
    // The bar column is bar or background only.
    CHECK_EQ(c.count_other(l.x, l.y, l.x + BAR_WIDTH, l.y + CELL_HEIGHT, col.bar ? col.bar_color : col.background,
                           col.background),
             0);
  }
}

}  // namespace

TEST(render_field_widths) {
  // Labels are ter-u14n, 8 px per glyph; units start at x + 116 (left column)
  // or x + 122 (right column).
  CHECK_EQ(value_field_width(Metric::PM2_5), 58);
  CHECK_EQ(value_field_width(Metric::PM10), 66);
  CHECK_EQ(value_field_width(Metric::PM1), 74);
  CHECK_EQ(value_field_width(Metric::CO2), 80);
  CHECK_EQ(value_field_width(Metric::VOC), 80);
  CHECK_EQ(value_field_width(Metric::NOX), 80);
  CHECK_EQ(value_field_width(Metric::TEMP), 66);
  CHECK_EQ(value_field_width(Metric::HUM), 80);

  // Worst cases from the plan's table.
  CHECK_EQ(measure_value(Metric::PM2_5, "1000"), 56);  // the SEN65's top of range
  CHECK(value_fits(Metric::PM2_5, "1000"));
  CHECK(value_fits(Metric::PM10, "1000"));
  CHECK(value_fits(Metric::PM1, "1000"));
  CHECK_EQ(measure_value(Metric::PM2_5, "99.9"), 44);  // 2 x 14 + 2 x 8
  CHECK(value_fits(Metric::PM2_5, "99.9"));
  CHECK_EQ(measure_value(Metric::CO2, "40000"), 70);
  CHECK(value_fits(Metric::CO2, "40000"));
  CHECK_EQ(measure_value(Metric::VOC, "500"), 42);
  CHECK(value_fits(Metric::VOC, "500"));
  CHECK(value_fits(Metric::NOX, "500"));
  CHECK_EQ(measure_value(Metric::TEMP, "-12.3"), 58);  // 3 x 14 + 2 x 8
  CHECK(value_fits(Metric::TEMP, "-12.3"));
  CHECK(value_fits(Metric::TEMP, "104.0"));
  CHECK_EQ(measure_value(Metric::HUM, "100"), 42);
  CHECK(value_fits(Metric::HUM, "100"));

  // Tenths are small only for PM and temperature.
  CHECK_EQ(measure_value(Metric::TEMP, "22.4"), 44);
  CHECK_EQ(measure_value(Metric::CO2, "1.5"), 42);
  CHECK_EQ(measure_value(Metric::HUM, "1.5"), 42);

  // "100.0" (58 px) would exactly fill PM2.5's field: format_value never
  // makes it (PM drops tenths from 100), and one more glyph overflows.
  CHECK_EQ(measure_value(Metric::PM2_5, "100.0"), 58);
  CHECK(value_fits(Metric::PM2_5, "100.0"));
  CHECK(!value_fits(Metric::PM2_5, "1000.0"));
  CHECK(!value_fits(Metric::PM2_5, "10000"));
  CHECK(!value_fits(Metric::PM10, "10000"));
  CHECK(value_fits(Metric::PM1, "10000"));
  CHECK(!value_fits(Metric::PM1, "100000"));
  CHECK(value_fits(Metric::CO2, "99999"));
  CHECK(!value_fits(Metric::CO2, "100000"));
  CHECK(!value_fits(Metric::VOC, "100000"));
  CHECK(value_fits(Metric::TEMP, "-99.5"));     // 42 + 16 = 58
  CHECK(value_fits(Metric::TEMP, "199.5"));     // the top of the sanity range in C
  CHECK(!value_fits(Metric::TEMP, "-100.5"));   // 56 + 16 = 72
  CHECK(value_fits(Metric::HUM, "10000"));
  CHECK(!value_fits(Metric::HUM, "100000"));
  CHECK_EQ(measure_text(FONT_BOLD28, "----"), 56);
  CHECK(value_fits(Metric::PM2_5, "----"));  // the overflow mark fits every field
}

TEST(render_text_metrics) {
  // Terminus boxes are the whole cell: ter-u14n 8x14 (baseline 12),
  // ter-u16b 8x16 (12), ter-u28b 14x28 (22).
  CHECK_EQ(FONT_TEXT14.baseline, 12);
  CHECK_EQ(FONT_TEXT16.baseline, 12);
  CHECK_EQ(FONT_BOLD28.baseline, 22);
  CHECK_EQ(centered_top(FONT_TEXT14, "PM2.5", 41), 34);  // box 34..47 around 41
  CHECK_EQ(centered_top(FONT_TEXT16, "\xC2\xB0" "C", 41), 33);
  CHECK_EQ(centered_top(FONT_BOLD28, "12", 41), 27);
  CHECK_EQ(measure_text(FONT_TEXT14, "PM2.5"), 40);
  CHECK_EQ(measure_text(FONT_TEXT14, "ppm"), 24);
  CHECK_EQ(measure_text(FONT_TEXT16, "\xC2\xB0" "C"), 16);  // the degree sign is one glyph
  CHECK_EQ(measure_text(FONT_TEXT16, "SENSOR MISSING"), 112);
  CHECK_EQ(measure_text(FONT_BOLD28, "40000"), 70);
  CHECK_EQ(utf8_length("\xC2\xB5g/m\xC2\xB3"), 5u);
  CHECK(find_glyph(FONT_BOLD28, '?') == nullptr);
  CHECK(find_glyph(FONT_BOLD28, ' ') != nullptr);
  CHECK(find_glyph(FONT_TEXT14, 0xB0) != nullptr);
  CHECK(find_glyph(FONT_TEXT16, 0xB0) != nullptr);
  CHECK(find_glyph(FONT_TEXT16, 0xB5) != nullptr);
  CHECK_EQ(FONT_TEXT14.glyph_count, 98);
  CHECK_EQ(FONT_TEXT16.glyph_count, 98);
  CHECK_EQ(FONT_BOLD28.glyph_count, 13);
  CHECK_EQ(SPRITE_PM_UNITS.width, 30);
  CHECK_EQ(SPRITE_PM_UNITS.height, 12);
  CHECK_EQ(SPRITE_PM_UNITS.stride, 4);
  // Malformed UTF-8 becomes U+FFFD, drawn as '?'.
  const char bad[] = "\xC3";
  const char *p = bad;
  CHECK_EQ(utf8_next(&p, bad + 1), 0xFFFDu);
  CHECK_EQ(measure_text(FONT_TEXT14, "\xC3\xA9"), 8);  // e-acute is not in the font: '?'
  CHECK_EQ(measure_text(FONT_BOLD28, "A"), 14);         // no '?' either: half the size
}

TEST(render_geometry) {
  Snapshot s = sample_snapshot();
  for (auto &c : s.cells)
    c.state = CellState::HIGH;  // every cell filled red, to see the boxes
  Canvas c = render(s);
  CHECK(c.canary_intact());
  CHECK_EQ(c.out_of_bounds, 0);
  CHECK_EQ(c.count(0, 0, CANVAS_WIDTH, CANVAS_HEIGHT, UNDRAWN), 0);  // every pixel painted
  const int xs[2] = {4, 162}, ys[4] = {24, 60, 96, 132};
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    const CellLayout &l = cell_layout(i);
    CHECK_EQ(l.x, xs[i % 2]);
    CHECK_EQ(l.y, ys[i / 2]);
    // Corners inside are red; the pixel beyond each edge is background.
    CHECK(c.at(l.x, l.y) == pal::RED);
    CHECK(c.at(l.x + 153, l.y + 33) == pal::RED);
    CHECK(c.at(l.x - 1, l.y) == pal::BACKGROUND);
    CHECK(c.at(l.x + 154, l.y) == pal::BACKGROUND);
    CHECK(c.at(l.x, l.y - 1) == pal::BACKGROUND);
    CHECK(c.at(l.x, l.y + 34) == pal::BACKGROUND);
  }
  // Order: row by row, PM2.5 | CO2, PM10 | VOC, PM1 | NOx, TEMP | HUM.
  CHECK(cell_layout(0).metric == Metric::PM2_5);
  CHECK(cell_layout(1).metric == Metric::CO2);
  CHECK(cell_layout(5).metric == Metric::NOX);
  CHECK(cell_layout(7).metric == Metric::HUM);
  // 4 px margins left, right and between the columns; 2 px between rows;
  // 4 px at the bottom; the header gap rows 22..23.
  CHECK_EQ(c.count(0, 22, 4, 170, pal::BACKGROUND), 4 * 148);
  CHECK_EQ(c.count(316, 22, 320, 170, pal::BACKGROUND), 4 * 148);
  CHECK_EQ(c.count(158, 22, 162, 170, pal::BACKGROUND), 4 * 148);
  for (int gap : {58, 94, 130})
    CHECK_EQ(c.count(0, gap, 320, gap + 2, pal::BACKGROUND), 320 * 2);
  CHECK_EQ(c.count(0, 166, 320, 170, pal::BACKGROUND), 320 * 4);
  CHECK_EQ(c.count(0, 22, 320, 24, pal::BACKGROUND), 320 * 2);
  // 8 cells of 154 x 34, all red.
  CHECK_EQ(c.count(0, 22, 320, 170, pal::RED) + c.count(0, 22, 320, 170, pal::VALUE) +
               c.count(0, 22, 320, 170, pal::HIGH_LABEL),
           8 * 154 * 34);
  // Header rule at y = 21 from x = 4 to 315, nothing else on that row.
  CHECK_EQ(c.count(4, 21, 316, 22, pal::RULE), 312);
  CHECK(c.at(3, 21) == pal::BACKGROUND);
  CHECK(c.at(316, 21) == pal::BACKGROUND);
  CHECK_EQ(c.count(0, 20, 320, 21, pal::BACKGROUND), 320);  // header text clear of the rule
  CHECK_EQ(c.count(0, 0, 320, 3, pal::BACKGROUND), 320 * 3);
}

TEST(render_colors_for) {
  CellColors n = colors_for(CellState::NORMAL);
  CHECK(n.background == pal::CELL && n.bar && n.bar_color == pal::GREEN && n.value == pal::VALUE);
  CellColors e = colors_for(CellState::ELEVATED);
  CHECK(e.background == pal::CELL && e.bar && e.bar_color == pal::AMBER && e.value == pal::AMBER);
  CellColors h = colors_for(CellState::HIGH);
  CHECK(h.background == pal::RED && !h.bar && h.value == pal::VALUE);
  for (CellState st : {CellState::FAULT, CellState::OVERFLOW}) {
    CellColors f = colors_for(st);
    CHECK(f.background == pal::CELL && f.bar && f.bar_color == pal::FAULT_BAR && f.value == pal::AMBER);
  }
  CellColors p = colors_for(CellState::PLACEHOLDER);
  CHECK(p.background == pal::CELL && !p.bar && p.value == pal::PLACEHOLDER);
  // Section 6 values.
  CHECK(pal::CELL == rgb_hex(0x15181C));
  CHECK(pal::GREEN == rgb_hex(0x34C759));
  CHECK(pal::AMBER == rgb_hex(0xFFB020));
  CHECK(pal::RED == rgb_hex(0xC62828));
  CHECK(pal::FAULT_BAR == rgb_hex(0x5F6368));
  CHECK(pal::PLACEHOLDER == rgb_hex(0x6B7075));
  CHECK(pal::LABEL == rgb_hex(0x9AA0A6));
  CHECK(pal::STAMP == rgb_hex(0x9AA0A6));
  CHECK(pal::ALERT == rgb_hex(0xFF5252));
  CHECK(pal::BACKGROUND == rgb_hex(0x000000));
  // RGB565: white and black survive; others land on the 5-6-5 grid.
  CHECK(rgb565_quantize(pal::VALUE) == pal::VALUE);
  CHECK(rgb565_quantize(pal::BACKGROUND) == pal::BACKGROUND);
  CHECK_EQ(rgb565(pal::VALUE), 0xFFFF);
  CHECK_EQ(rgb565(rgb_hex(0xFF0000)), 0xF800);
  CHECK_EQ(rgb565(rgb_hex(0x00FF00)), 0x07E0);
  CHECK_EQ(rgb565(rgb_hex(0x0000FF)), 0x001F);
  Rgb q = rgb565_quantize(pal::AMBER);
  CHECK(rgb565(q) == rgb565(pal::AMBER));
  CHECK(rgb565_quantize(q) == q);  // idempotent
}

TEST(render_normal_layout) {
  Snapshot s = sample_snapshot();
  Canvas c = render(s);
  c.write_ppm("normal");
  CHECK(c.canary_intact());
  CHECK_EQ(c.count(0, 0, CANVAS_WIDTH, CANVAS_HEIGHT, UNDRAWN), 0);
  check_cell_columns(c, s);
  // Normal cells: green bar, white value, grey label.
  Box pm = cell_box(Metric::PM2_5);
  CHECK_EQ(c.count(pm.x0, pm.y0, pm.x0 + BAR_WIDTH, pm.y1, pal::GREEN), BAR_WIDTH * CELL_HEIGHT);
  CHECK(c.at(pm.x0 + BAR_WIDTH, pm.y0) == pal::CELL);
  CHECK(c.count(pm.x0, pm.y0, pm.x1, pm.y1, pal::VALUE) > 50);
  CHECK(c.count(pm.x0, pm.y0, pm.x1, pm.y1, pal::LABEL) > 20);
  // Value right edge before value_right (114). Units sit on the value's
  // baseline (y = 49 in row 1): the PM sprite at (120, 39), 30 x 12, with
  // ter-u12n's 10 px ascent above the baseline.
  int vr = c.rightmost(pm.x0 + 56, pm.y0, 120, pm.y1, pal::VALUE);
  CHECK(vr >= 104 && vr < 114);
  CHECK(c.count(120, 39, 150, 51, pal::VALUE) > 20);
  CHECK_EQ(c.count(116, pm.y0, 154, 39, pal::VALUE), 0);
  CHECK_EQ(c.count(116, 51, 154, pm.y1, pal::VALUE), 0);
  // Digit ink ends on the row above the baseline; so do "%" and "idx".
  CHECK_EQ(c.bottom_row(pm.x0 + 56, pm.y0, 114, pm.y1, pal::VALUE), 48);
  Box hum = cell_box(Metric::HUM);
  int hum_ux = unit_x(cell_layout_for(Metric::HUM));
  CHECK_EQ(c.bottom_row(hum_ux, hum.y0, hum_ux + 8, hum.y1, pal::VALUE),
           c.bottom_row(hum.x0 + 56, hum.y0, hum_ux - 6, hum.y1, pal::VALUE));
  Box voc = cell_box(Metric::VOC);
  int voc_ux = unit_x(cell_layout_for(Metric::VOC));
  CHECK_EQ(c.bottom_row(voc_ux, voc.y0, voc_ux + 24, voc.y1, pal::VALUE),
           c.bottom_row(voc.x0 + 56, voc.y0, voc_ux - 6, voc.y1, pal::VALUE));
  // PM10 "12.4": the ".4" is small, on the same baseline as "12".
  Box p10 = cell_box(Metric::PM10);
  int digits_x = value_right(cell_layout_for(Metric::PM10)) - measure_value(Metric::PM10, "12.4");
  CHECK(c.top_row(digits_x + 28, p10.y0, digits_x + 44, p10.y1, pal::VALUE) >
        c.top_row(digits_x, p10.y0, digits_x + 28, p10.y1, pal::VALUE) + 4);
  CHECK_EQ(c.bottom_row(digits_x + 28 + 8, p10.y0, digits_x + 44, p10.y1, pal::VALUE),
           c.bottom_row(digits_x, p10.y0, digits_x + 28, p10.y1, pal::VALUE));
  // TEMP: "°C" in ter-u16b from x 120 (the PM sprite's left edge) to 136.
  Box t = cell_box(Metric::TEMP);
  CHECK(c.rightmost(116, t.y0, 158, t.y1, pal::VALUE) < 136);
  CHECK(c.leftmost(116, t.y0, 158, t.y1, pal::VALUE) >= 120);
  // HUM "%" from x 284 (the left edge of "ppm" / "idx") to 292.
  Box hu = cell_box(Metric::HUM);
  CHECK(c.leftmost(280, hu.y0, 316, hu.y1, pal::VALUE) >= 284);
  CHECK(c.rightmost(280, hu.y0, 316, hu.y1, pal::VALUE) < 292);
  // Left column: TEMP's decimal point is in the same 8 px column as the PM
  // ones ("22.4" and "12.4" both end at 114, tenths 8 px each).
  CHECK_EQ(value_right(cell_layout_for(Metric::TEMP)), value_right(cell_layout_for(Metric::PM2_5)));
  for (Metric m : {Metric::PM2_5, Metric::PM10, Metric::PM1, Metric::TEMP}) {
    Box b = cell_box(m);
    CHECK(c.count(98, b.y0, 106, b.y1, pal::VALUE) > 0);  // the '.' column
    CHECK_EQ(c.rightmost(56, b.y0, 116, b.y1, pal::VALUE) / 2, 112 / 2);  // tenths end at 112..113
  }
  // Right column: HUM's last digit ends where VOC's and NOx's do.
  CHECK_EQ(value_right(cell_layout_for(Metric::HUM)), value_right(cell_layout_for(Metric::VOC)));
  Box vo = cell_box(Metric::VOC);
  CHECK_EQ(c.rightmost(198, hu.y0, 280, hu.y1, pal::VALUE), c.rightmost(198, vo.y0, 280, vo.y1, pal::VALUE));
  // CO2 placeholder: no bar, grey "--" and grey "ppm".
  Box co = cell_box(Metric::CO2);
  CHECK_EQ(c.count(co.x0, co.y0, co.x0 + BAR_WIDTH, co.y1, pal::CELL), BAR_WIDTH * CELL_HEIGHT);
  CHECK(c.count(co.x0, co.y0, co.x1, co.y1, pal::PLACEHOLDER) > 20);
  CHECK(c.count(284, co.y0, 308, co.y1, pal::PLACEHOLDER) > 10);
  CHECK_EQ(c.count(co.x0, co.y0, co.x1, co.y1, pal::VALUE), 0);
  // Labels start at x + 8 in grey.
  CHECK(c.leftmost(pm.x0, pm.y0, pm.x0 + 40, pm.y1, pal::LABEL) >= 12);
  CHECK(c.leftmost(co.x0, co.y0, co.x0 + 40, co.y1, pal::LABEL) >= 170);
  // Header: white title from x = 4, grey stamp ending at x 316.
  CHECK(c.leftmost(0, 0, 160, 21, pal::TITLE) >= 4);
  CHECK(c.rightmost(0, 0, 160, 21, pal::TITLE) < 4 + 10 * 8);
  CHECK(c.count(160, 0, 320, 21, pal::STAMP) > 30);
  CHECK(c.rightmost(160, 0, 320, 21, pal::STAMP) < 316);
  CHECK(c.leftmost(160, 0, 320, 21, pal::STAMP) >= 316 - 12 * 8);
  CHECK_EQ(c.count(0, 0, 320, 21, pal::ALERT), 0);
}

TEST(render_states_and_colors) {
  Snapshot s = sample_snapshot();
  set_cell(s, Metric::PM2_5, CellState::HIGH, "48.3", 48.3f);
  set_cell(s, Metric::PM10, CellState::HIGH, "60.7", 60.7f);
  set_cell(s, Metric::PM1, CellState::HIGH, "30.2", 30.2f);
  set_cell(s, Metric::VOC, CellState::ELEVATED, "180", 180);
  set_cell(s, Metric::NOX, CellState::FAULT, "--");
  set_cell(s, Metric::HUM, CellState::OVERFLOW, "----", 46);
  set_cell(s, Metric::CO2, CellState::ELEVATED, "1200", 1200);
  Canvas c = render(s);
  c.write_ppm("mixed");
  CHECK(c.canary_intact());
  check_cell_columns(c, s);
  // High: red fill, no bar, white value and sprite, pink label, no grey.
  Box pm = cell_box(Metric::PM2_5);
  CHECK(c.at(pm.x0, pm.y0) == pal::RED);
  CHECK_EQ(c.count(pm.x0, pm.y0, pm.x0 + BAR_WIDTH, pm.y1, pal::RED), BAR_WIDTH * CELL_HEIGHT);
  CHECK_EQ(c.count_other(pm.x0, pm.y0, pm.x1, pm.y1, pal::RED, pal::VALUE) -
               c.count(pm.x0, pm.y0, pm.x1, pm.y1, pal::HIGH_LABEL),
           0);
  CHECK(c.count(pm.x0, pm.y0, pm.x1, pm.y1, pal::HIGH_LABEL) > 20);
  CHECK(c.count(120, 35, 150, 47, pal::VALUE) > 20);  // the sprite in white
  // Elevated: amber bar, amber value and unit, grey label.
  for (Metric m : {Metric::VOC, Metric::CO2}) {
    Box b = cell_box(m);
    CHECK_EQ(c.count(b.x0, b.y0, b.x0 + BAR_WIDTH, b.y1, pal::AMBER), BAR_WIDTH * CELL_HEIGHT);
    CHECK(c.count(b.x0 + BAR_WIDTH, b.y0, b.x1, b.y1, pal::AMBER) > 50);
    CHECK(c.count(284, b.y0, 308, b.y1, pal::AMBER) > 10);  // "ppm" / "idx"
    CHECK_EQ(c.count(b.x0, b.y0, b.x1, b.y1, pal::VALUE), 0);
    CHECK(c.count(b.x0, b.y0, b.x1, b.y1, pal::LABEL) > 10);
  }
  // Fault: grey bar, amber "--", "idx" kept.
  Box nx = cell_box(Metric::NOX);
  CHECK_EQ(c.count(nx.x0, nx.y0, nx.x0 + BAR_WIDTH, nx.y1, pal::FAULT_BAR), BAR_WIDTH * CELL_HEIGHT);
  CHECK(c.count(nx.x0 + BAR_WIDTH, nx.y0, 278, nx.y1, pal::AMBER) > 20);
  CHECK(c.count(284, nx.y0, 308, nx.y1, pal::AMBER) > 10);
  // Overflow: grey bar, amber "----" right-aligned at 278, "%" kept.
  Box hu = cell_box(Metric::HUM);
  CHECK_EQ(c.count(hu.x0, hu.y0, hu.x0 + BAR_WIDTH, hu.y1, pal::FAULT_BAR), BAR_WIDTH * CELL_HEIGHT);
  int r = c.rightmost(hu.x0 + BAR_WIDTH, hu.y0, 282, hu.y1, pal::AMBER);
  CHECK(r < 278 && r >= 268);
  CHECK(c.leftmost(hu.x0 + 40, hu.y0, 282, hu.y1, pal::AMBER) >= 278 - 56);
  CHECK(c.count(284, hu.y0, 292, hu.y1, pal::AMBER) > 5);
  // Normal TEMP is unaffected: green bar, white value.
  Box t = cell_box(Metric::TEMP);
  CHECK_EQ(c.count(t.x0, t.y0, t.x0 + BAR_WIDTH, t.y1, pal::GREEN), BAR_WIDTH * CELL_HEIGHT);
}

TEST(render_placeholder_and_pm_sprite) {
  Snapshot s = sample_snapshot();
  set_cell(s, Metric::PM2_5, CellState::PLACEHOLDER, "--");
  set_cell(s, Metric::PM10, CellState::OVERFLOW, "----", 1e6f);
  set_cell(s, Metric::PM1, CellState::FAULT, "--");
  Canvas c = render(s);
  CHECK(c.canary_intact());
  // No sprite beside "--" (placeholder or fault).
  CHECK_EQ(c.count(116, 24, 158, 58, pal::PLACEHOLDER), 0);
  CHECK_EQ(c.count(116, 96, 158, 130, pal::AMBER), 0);
  // Placeholder: no bar, grey "--" right-aligned at 114.
  CHECK_EQ(c.count(4, 24, 10, 58, pal::CELL), BAR_WIDTH * CELL_HEIGHT);
  int r = c.rightmost(56, 24, 116, 58, pal::PLACEHOLDER);
  CHECK(r >= 104 && r < 114);
  CHECK(c.leftmost(56, 24, 116, 58, pal::PLACEHOLDER) >= 114 - 28);
  // Kept on overflow, amber like the "----".
  CHECK(c.count(120, 71, 150, 83, pal::AMBER) > 20);
  CHECK(c.leftmost(48, 60, 116, 94, pal::AMBER) >= 114 - 56);
}

TEST(render_value_wider_than_field_is_never_drawn) {
  Snapshot s = sample_snapshot();
  set_cell(s, Metric::PM2_5, CellState::NORMAL, "123456", 123456);  // caller got it wrong
  set_cell(s, Metric::CO2, CellState::NORMAL, "1234567", 1234567);
  set_cell(s, Metric::TEMP, CellState::NORMAL, "-1000.5", -1000.5f);
  Canvas c = render(s);
  CHECK(c.canary_intact());
  check_cell_columns(c, s);
  // Drawn as "----": 56 px wide, right edge before value_right.
  CHECK(c.leftmost(56, 24, 116, 58, pal::VALUE) >= 114 - 56);
  CHECK(c.leftmost(198, 24, 280, 58, pal::VALUE) >= 278 - 56);
  CHECK(c.leftmost(48, 132, 116, 166, pal::VALUE) >= 114 - 56);
  // No small fraction in "----": its top row matches the "--" glyph height.
  CHECK_EQ(c.top_row(58, 24, 114, 58, pal::VALUE), c.top_row(58 + 14, 24, 58 + 28, 58, pal::VALUE));
}

TEST(render_header_titles_and_stamps) {
  Snapshot s = sample_snapshot();
  snprintf(s.title, sizeof(s.title), "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123");  // 30 glyphs
  snprintf(s.stamp, sizeof(s.stamp), "-- --- --:--");
  Canvas c = render(s);
  c.write_ppm("header_long_title");
  CHECK(c.canary_intact());
  // 13 glyphs + "..." = 16 glyphs of 8 px = 128 px from x = 4.
  int title_right = c.rightmost(0, 0, 200, 21, pal::TITLE);
  CHECK(title_right < 4 + 128);
  CHECK(title_right >= 4 + 127 - 8);  // the last '.' is in the 16th glyph
  CHECK(c.count(4 + 13 * 8, 0, 4 + 16 * 8, 21, pal::TITLE) > 3);  // the "..."
  CHECK(c.rightmost(0, 0, 4 + 13 * 8, 21, pal::TITLE) >= 4 + 12 * 8);  // "M" is drawn
  int stamp_left = c.leftmost(140, 0, 320, 21, pal::STAMP);
  CHECK(stamp_left >= 316 - 12 * 8);
  CHECK(c.rightmost(140, 0, 320, 21, pal::STAMP) < 316);

  // Exactly 16 glyphs: drawn whole, no "...".
  snprintf(s.title, sizeof(s.title), "ABCDEFGHIJKLMNOP");
  Canvas c16 = render(s);
  CHECK(c16.count(4 + 15 * 8, 0, 4 + 16 * 8, 21, pal::TITLE) > 10);  // "P", not "."
  CHECK(c16.top_row(4 + 13 * 8, 0, 4 + 16 * 8, 21, pal::TITLE) < c.top_row(4 + 13 * 8, 0, 4 + 16 * 8, 21, pal::TITLE));
  CHECK(c16.rightmost(0, 0, 200, 21, pal::TITLE) < 4 + 128);

  // Multi-byte titles count glyphs, not bytes: 20 x "°" is shortened to 16.
  std::string deg;
  for (int i = 0; i < 20; i++)
    deg += "\xC2\xB0";
  snprintf(s.title, sizeof(s.title), "%s", deg.c_str());
  Canvas cd = render(s);
  CHECK(cd.rightmost(0, 0, 200, 21, pal::TITLE) < 4 + 128);
  CHECK(cd.count(4 + 13 * 8, 0, 4 + 16 * 8, 21, pal::TITLE) > 3);

  snprintf(s.title, sizeof(s.title), "K\xC3\xBC" "che");  // u-umlaut is not in the font: '?'
  snprintf(s.stamp, sizeof(s.stamp), "NO SAMPLE YET");
  Canvas c2 = render(s);
  CHECK(c2.canary_intact());
  CHECK_EQ(c2.count(0, 0, CANVAS_WIDTH, CANVAS_HEIGHT, UNDRAWN), 0);
  CHECK(c2.leftmost(140, 0, 320, 21, pal::STAMP) >= 316 - 13 * 8);
}

TEST(render_sensor_missing) {
  Snapshot s = sample_snapshot();
  for (Metric m : SEN65_METRICS)
    set_cell(s, m, CellState::FAULT, "--");
  snprintf(s.stamp, sizeof(s.stamp), "SENSOR MISSING");
  s.stamp_alert = true;
  Canvas c = render(s);
  c.write_ppm("sensor_missing");
  CHECK(c.canary_intact());
  check_cell_columns(c, s);
  // The error is alert red, right-aligned at 316 (112 px from 204); no grey
  // stamp; the title stays white.
  CHECK(c.count(140, 0, 320, 21, pal::ALERT) > 50);
  CHECK_EQ(c.count(0, 0, 320, 21, pal::STAMP), 0);
  CHECK(c.rightmost(140, 0, 320, 21, pal::ALERT) < 316);
  CHECK(c.rightmost(140, 0, 320, 21, pal::ALERT) >= 316 - 8);
  CHECK(c.leftmost(140, 0, 320, 21, pal::ALERT) >= 204);
  CHECK(c.leftmost(140, 0, 320, 21, pal::ALERT) < 204 + 8);
  CHECK(c.count(0, 0, 140, 21, pal::TITLE) > 20);
  // SEN65 cells: grey bar, amber "--"; CO2 keeps its grey placeholder.
  for (Metric m : SEN65_METRICS) {
    Box b = cell_box(m);
    CHECK_EQ(c.count(b.x0, b.y0, b.x0 + BAR_WIDTH, b.y1, pal::FAULT_BAR), BAR_WIDTH * CELL_HEIGHT);
    CHECK(c.count(b.x0, b.y0, b.x1, b.y1, pal::AMBER) > 20);
  }
  Box co = cell_box(Metric::CO2);
  CHECK(c.count(co.x0, co.y0, co.x1, co.y1, pal::PLACEHOLDER) > 20);
  CHECK_EQ(c.count(co.x0, co.y0, co.x1, co.y1, pal::AMBER), 0);
  // No PM sprite beside "--".
  CHECK_EQ(c.count(116, 24, 158, 130, pal::AMBER), 0);
}

TEST(render_fahrenheit) {
  Snapshot s = sample_snapshot();
  s.fahrenheit = true;
  set_cell(s, Metric::TEMP, CellState::NORMAL, "72.3", 22.4f);
  Canvas f = render(s);
  f.write_ppm("fahrenheit");
  check_cell_columns(f, s);
  s.fahrenheit = false;
  Canvas cc = render(s);
  // Only the unit differs: "°F" vs "°C" in x 120..136.
  int diff_outside = 0, diff_unit = 0;
  for (int y = 0; y < CANVAS_HEIGHT; y++)
    for (int x = 0; x < CANVAS_WIDTH; x++)
      if (f.at(x, y) != cc.at(x, y))
        (x >= 120 && x < 136 && y >= 132 && y < 166 ? diff_unit : diff_outside)++;
  CHECK_EQ(diff_outside, 0);
  CHECK(diff_unit > 5);
  // The degree sign is the same glyph in both.
  CHECK_EQ(f.count(120, 132, 128, 166, pal::VALUE), cc.count(120, 132, 128, 166, pal::VALUE));
  // The widest Fahrenheit value still fits beside the label.
  set_cell(s, Metric::TEMP, CellState::NORMAL, "-12.3", -24.6f);
  s.fahrenheit = true;
  Canvas w = render(s);
  check_cell_columns(w, s);
  CHECK(w.leftmost(48, 132, 116, 166, pal::VALUE) >= 114 - 58);
}

TEST(render_worst_cases_fit) {
  Snapshot s = sample_snapshot();
  set_cell(s, Metric::PM2_5, CellState::NORMAL, "1000", 1000);
  set_cell(s, Metric::PM10, CellState::NORMAL, "1000", 1000);
  set_cell(s, Metric::PM1, CellState::NORMAL, "99.9", 99.9f);
  set_cell(s, Metric::CO2, CellState::NORMAL, "40000", 40000);
  set_cell(s, Metric::VOC, CellState::NORMAL, "500", 500);
  set_cell(s, Metric::NOX, CellState::NORMAL, "500", 500);
  set_cell(s, Metric::TEMP, CellState::NORMAL, "-12.3", -12.3f);
  set_cell(s, Metric::HUM, CellState::NORMAL, "100", 100);
  Canvas c = render(s);
  c.write_ppm("pm_worst");
  CHECK(c.canary_intact());
  check_cell_columns(c, s);
  // "1000" drawn as is (not "----"): four glyphs from 114 - 56 = 58.
  int l = c.leftmost(52, 24, 116, 58, pal::VALUE);
  CHECK(l >= 58 && l < 66);
  // The label ends at 52; 2 px spare between the field and "1000".
  CHECK_EQ(c.count(52, 24, 58, 58, pal::VALUE), 0);
  // CO2 "40000": 70 px ending before 278.
  CHECK(c.leftmost(194, 24, 280, 58, pal::VALUE) >= 278 - 70);
}

TEST(render_deterministic) {
  Snapshot s = sample_snapshot();
  Canvas a = render(s), b = render(s);
  CHECK(a.px == b.px);
  // Drawing twice over the same canvas gives the same page.
  draw_dashboard(a.raster(), s);
  CHECK(a.px == b.px);
}

TEST(render_refuses_small_canvas) {
  Canvas small(319, 170);
  draw_dashboard(small.raster(), sample_snapshot());
  CHECK_EQ(small.count(0, 0, 319, 170, UNDRAWN), 319 * 170);
  Canvas shortc(320, 169);
  draw_dashboard(shortc.raster(), sample_snapshot());
  CHECK_EQ(shortc.count(0, 0, 320, 169, UNDRAWN), 320 * 169);
  Raster null_sink{nullptr, nullptr, 320, 170};
  draw_dashboard(null_sink, sample_snapshot());  // no crash
}

TEST(render_clipping) {
  const Rgb A = rgb_hex(0x112233), B = rgb_hex(0x445566), F = rgb_hex(0xF0F0F0);
  Canvas c(40, 20);
  Raster r = c.raster();
  fill_rect(r, -10, -10, 100, 100, A);
  CHECK_EQ(c.count(0, 0, 40, 20, A), 800);
  fill_rect(r, 5, 5, 0, 10, B);
  fill_rect(r, 5, 5, -3, 10, B);
  CHECK_EQ(c.count(0, 0, 40, 20, B), 0);
  fill_rect(r, 2147483000, 0, 2000, 5, B);  // no overflow
  fill_rect(r, -2147483000, 0, 5, 5, B);
  CHECK_EQ(c.count(0, 0, 40, 20, B), 0);
  hline(r, 35, 3, 10, B);  // clipped at the right edge
  CHECK_EQ(c.count(0, 0, 40, 20, B), 5);
  CHECK(c.canary_intact());
  CHECK_EQ(c.out_of_bounds, 0);

  // A sprite cut at the left edge keeps its source columns.
  Canvas full(60, 20), cut(60, 20);
  blit_1bpp(full.raster(), 10, 2, SPRITE_PM_UNITS.width, SPRITE_PM_UNITS.height, SPRITE_PM_UNITS.data,
            SPRITE_PM_UNITS.stride, F);
  blit_1bpp(cut.raster(), -7, 2, SPRITE_PM_UNITS.width, SPRITE_PM_UNITS.height, SPRITE_PM_UNITS.data,
            SPRITE_PM_UNITS.stride, F);
  bool same = true;
  for (int y = 0; y < 20; y++)
    for (int x = 0; x < 23; x++)
      if (full.at(x + 17, y) != cut.at(x, y))
        same = false;
  CHECK(same);
  CHECK(cut.canary_intact());
  CHECK_EQ(cut.out_of_bounds, 0);
  // Cut at the bottom-right corner too.
  Canvas corner(20, 8);
  blit_1bpp(corner.raster(), 5, -3, SPRITE_PM_UNITS.width, SPRITE_PM_UNITS.height, SPRITE_PM_UNITS.data,
            SPRITE_PM_UNITS.stride, F);
  CHECK(corner.canary_intact());
  CHECK_EQ(corner.out_of_bounds, 0);
  CHECK(corner.count(0, 0, 20, 8, F) > 0);
  // Zero bits are transparent: the background survives.
  Canvas bg(40, 20);
  fill_rect(bg.raster(), 0, 0, 40, 20, A);
  blit_1bpp(bg.raster(), 0, 0, SPRITE_PM_UNITS.width, SPRITE_PM_UNITS.height, SPRITE_PM_UNITS.data,
            SPRITE_PM_UNITS.stride, F);
  CHECK(bg.count(0, 0, 40, 20, A) > 300);
  CHECK(bg.count(0, 0, 40, 20, F) > 20);
  CHECK(bg.count(30, 0, 40, 20, F) == 0);  // padding bits are not pixels
  // Bad arguments draw nothing.
  Canvas none(40, 20);
  blit_1bpp(none.raster(), 0, 0, 30, 12, nullptr, 4, F);
  blit_1bpp(none.raster(), 0, 0, 30, 12, SPRITE_PM_UNITS.data, 3, F);  // stride too small
  blit_1bpp(none.raster(), 0, 0, 0, 12, SPRITE_PM_UNITS.data, 4, F);
  CHECK_EQ(none.count(0, 0, 40, 20, UNDRAWN), 800);
  // Text off every edge stays inside.
  Canvas t(30, 10);
  draw_text(t.raster(), FONT_BOLD28, -5, -10, "88", F);
  draw_text(t.raster(), FONT_TEXT16, 25, 5, "ABC", F);
  CHECK(t.canary_intact());
  CHECK_EQ(t.out_of_bounds, 0);
  CHECK(t.count(0, 0, 30, 10, F) > 0);
}

TEST(render_preview_scenarios) {
  Snapshot s = sample_snapshot();
  for (auto &cell : s.cells) {
    cell.state = CellState::PLACEHOLDER;
    snprintf(cell.text, sizeof(cell.text), "--");
  }
  snprintf(s.stamp, sizeof(s.stamp), "NO SAMPLE YET");
  Canvas starting = render(s);
  starting.write_ppm("starting");
  CHECK_EQ(starting.count(0, 22, 320, 170, pal::GREEN), 0);
  CHECK_EQ(starting.count(0, 22, 320, 170, pal::AMBER), 0);
  CHECK_EQ(starting.count(0, 22, 320, 170, pal::VALUE), 0);

  Snapshot st = sample_snapshot();
  for (Metric m : SEN65_METRICS)
    set_cell(st, m, CellState::FAULT, "--");
  Canvas stale = render(st);
  stale.write_ppm("stale");
  check_cell_columns(stale, st);

  Snapshot hi = sample_snapshot();
  set_cell(hi, Metric::PM2_5, CellState::HIGH, "52.6", 52.6f);
  set_cell(hi, Metric::PM10, CellState::HIGH, "71.4", 71.4f);
  set_cell(hi, Metric::PM1, CellState::HIGH, "33.9", 33.9f);
  set_cell(hi, Metric::VOC, CellState::HIGH, "420", 420);
  set_cell(hi, Metric::NOX, CellState::ELEVATED, "35", 35);
  set_cell(hi, Metric::CO2, CellState::NORMAL, "9999", 9999);
  set_cell(hi, Metric::TEMP, CellState::NORMAL, "-40.0", -40);
  set_cell(hi, Metric::HUM, CellState::NORMAL, "100", 100);
  Canvas c = render(hi);
  c.write_ppm("high");
  CHECK(c.canary_intact());
  check_cell_columns(c, hi);

  Snapshot ov = sample_snapshot();
  set_cell(ov, Metric::PM2_5, CellState::OVERFLOW, "----", 12345);
  set_cell(ov, Metric::CO2, CellState::OVERFLOW, "----", 123456);
  set_cell(ov, Metric::TEMP, CellState::OVERFLOW, "----", -150);
  set_cell(ov, Metric::HUM, CellState::OVERFLOW, "----", 46);
  Canvas o = render(ov);
  o.write_ppm("overflow");
  check_cell_columns(o, ov);
  CHECK(o.count(120, 35, 150, 47, pal::AMBER) > 20);  // PM sprite kept, amber
}
