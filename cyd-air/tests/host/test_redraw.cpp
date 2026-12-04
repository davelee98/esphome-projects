// Redraw policy (plan 4.2): same_page, the redraw reasons and the test-page
// timer.

#include <cstdio>
#include <cstring>

#include "../../components/cyd_dashboard/dashboard_model.h"
#include "../../components/cyd_dashboard/dashboard_redraw.h"
#include "test_util.h"

using namespace esphome::cyd_dashboard;

namespace {

const uint32_t S = 1000;

void set_cell(Snapshot &s, Metric m, CellState st, const char *text, float raw = 0) {
  Cell &c = s.cells[metric_index(m)];
  c.state = st;
  c.raw = raw;
  snprintf(c.text, sizeof(c.text), "%s", text);
}

Snapshot page() {
  Snapshot s{};
  snprintf(s.title, sizeof(s.title), "INDOOR AIR");
  snprintf(s.stamp, sizeof(s.stamp), "23 NOV 14:35");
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

// The same page with every byte after each string's NUL set to junk, and
// different raw floats.
Snapshot junk_copy(const Snapshot &src) {
  Snapshot s;
  std::memset(&s, 0x5A, sizeof(s));
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    s.cells[i].state = src.cells[i].state;
    s.cells[i].raw = src.cells[i].raw + 0.04f;
    std::strcpy(s.cells[i].text, src.cells[i].text);
  }
  std::strcpy(s.title, src.title);
  std::strcpy(s.stamp, src.stamp);
  s.stamp_alert = src.stamp_alert;
  s.fahrenheit = src.fahrenheit;
  return s;
}

}  // namespace

TEST(redraw_same_page_ignores_raw_and_tails) {
  Snapshot a = page();
  Snapshot b = junk_copy(a);
  CHECK(std::memcmp(&a, &b, sizeof(a)) != 0);  // a memcmp would redraw
  CHECK(same_page(a, b));
  CHECK(same_page(b, a));
  b.cells[metric_index(Metric::PM2_5)].raw = 1e9f;  // raw alone is never drawn
  CHECK(same_page(a, b));
}

TEST(redraw_same_page_catches_every_drawn_field) {
  const Snapshot a = page();
  Snapshot b = a;
  b.cells[metric_index(Metric::VOC)].state = CellState::ELEVATED;
  CHECK(!same_page(a, b));
  b = a;
  snprintf(b.cells[metric_index(Metric::HUM)].text, sizeof(b.cells[0].text), "47");
  CHECK(!same_page(a, b));
  b = a;
  snprintf(b.cells[metric_index(Metric::CO2)].text, sizeof(b.cells[0].text), "--x");
  CHECK(!same_page(a, b));
  b = a;
  snprintf(b.title, sizeof(b.title), "INDOOR AIR 2");
  CHECK(!same_page(a, b));
  b = a;
  snprintf(b.stamp, sizeof(b.stamp), "23 NOV 14:36");
  CHECK(!same_page(a, b));
  b = a;
  b.stamp_alert = true;
  CHECK(!same_page(a, b));
  b = a;
  b.fahrenheit = true;
  CHECK(!same_page(a, b));
  // The last cell is compared too.
  b = a;
  b.cells[METRIC_COUNT - 1].state = CellState::FAULT;
  CHECK(!same_page(a, b));
}

TEST(redraw_reasons) {
  RedrawPolicy p;
  Snapshot a = page();
  CHECK(!p.has_drawn());
  CHECK_EQ(p.check(a), REDRAW_BOOT);  // boot only, not also a change
  p.on_drawn(a);
  CHECK(p.has_drawn());
  CHECK(same_page(p.drawn(), a));
  CHECK_EQ(p.check(a), REDRAW_NONE);
  CHECK_EQ(p.check(junk_copy(a)), REDRAW_NONE);

  Snapshot b = a;
  snprintf(b.cells[metric_index(Metric::PM2_5)].text, sizeof(b.cells[0].text), "8.3");
  CHECK_EQ(p.check(b), REDRAW_CHANGE);
  CHECK_EQ(p.check(b), REDRAW_CHANGE);  // check() alone changes nothing
  p.on_drawn(b);
  CHECK_EQ(p.check(b), REDRAW_NONE);
  CHECK_EQ(p.check(a), REDRAW_CHANGE);  // going back is a change too

  // The Redraw button: once, even on the same page; merged with a change.
  p.request();
  CHECK_EQ(p.check(b), REDRAW_REQUEST);
  CHECK_EQ(p.check(a), REDRAW_CHANGE | REDRAW_REQUEST);
  p.on_drawn(b);
  CHECK_EQ(p.check(b), REDRAW_NONE);  // spent by the draw

  // A request before the first draw rides with the boot page.
  RedrawPolicy q;
  q.request();
  CHECK_EQ(q.check(a), REDRAW_BOOT | REDRAW_REQUEST);
  q.on_drawn(a);
  CHECK_EQ(q.check(a), REDRAW_NONE);
}

TEST(redraw_test_pattern_timer) {
  RedrawPolicy p;
  CHECK(p.test_pattern(0) == TestPattern::NONE);
  p.start_test(TestPattern::MIXED, 10 * S);
  CHECK(p.test_pattern(10 * S) == TestPattern::MIXED);
  CHECK(p.test_pattern(69 * S) == TestPattern::MIXED);
  CHECK(p.test_pattern(70 * S - 1) == TestPattern::MIXED);
  CHECK(p.test_pattern(70 * S) == TestPattern::NONE);  // exactly 60 s
  CHECK(p.test_pattern(71 * S) == TestPattern::NONE);
  CHECK(p.test_pattern(10 * S) == TestPattern::NONE);  // expired for good

  // A new press restarts the timer, with either pattern.
  p.start_test(TestPattern::MIXED, 100 * S);
  CHECK(p.test_pattern(150 * S) == TestPattern::MIXED);
  p.start_test(TestPattern::HIGH, 150 * S);
  CHECK(p.test_pattern(170 * S) == TestPattern::HIGH);  // past the first press's 60 s
  CHECK(p.test_pattern(209 * S) == TestPattern::HIGH);
  CHECK(p.test_pattern(210 * S) == TestPattern::NONE);

  // millis() wraps during the test.
  const uint32_t near_wrap = 0xFFFFFFFFu - 20 * S;
  p.start_test(TestPattern::HIGH, near_wrap);
  CHECK(p.test_pattern(near_wrap + 10 * S) == TestPattern::HIGH);
  CHECK(p.test_pattern(30 * S) == TestPattern::HIGH);  // wrapped: 50 s in
  CHECK(p.test_pattern(39 * S) == TestPattern::HIGH);
  CHECK(p.test_pattern(40 * S) == TestPattern::NONE);  // 60 s after the press

  // Custom duration.
  RedrawPolicy q;
  q.set_test_duration(5 * S);
  q.start_test(TestPattern::MIXED, 0);
  CHECK(q.test_pattern(4 * S) == TestPattern::MIXED);
  CHECK(q.test_pattern(5 * S) == TestPattern::NONE);
  CHECK_EQ(RedrawPolicy::DEFAULT_TEST_MS, 60000u);
}

TEST(redraw_with_model_over_time) {
  // The component's tick: build, apply the live test pattern, check, draw.
  Model model;
  model.configure(ModelConfig{});
  RedrawPolicy policy;
  int draws = 0;
  uint8_t last = REDRAW_NONE;
  auto tick = [&](uint32_t now) {
    Snapshot s{};
    model.build(now, &s);
    snprintf(s.title, sizeof(s.title), "INDOOR AIR");
    snprintf(s.stamp, sizeof(s.stamp), "23 NOV 14:35");
    apply_test_pattern(policy.test_pattern(now), &s);
    last = policy.check(s);
    if (last != REDRAW_NONE) {
      policy.on_drawn(s);
      draws++;
    }
  };
  auto feed = [&](uint32_t now, float pm25) {
    model.on_sample(Metric::PM2_5, pm25, now);
    model.on_sample(Metric::PM10, 12, now);
    model.on_sample(Metric::PM1, 5, now);
    model.on_sample(Metric::VOC, 125, now);
    model.on_sample(Metric::NOX, 1, now);
    model.on_sample(Metric::TEMP, 22.4f, now);
    model.on_sample(Metric::HUM, 46, now);
  };
  tick(1 * S);
  CHECK_EQ(last, REDRAW_BOOT);  // placeholders at boot, without waiting
  tick(2 * S);
  CHECK_EQ(last, REDRAW_NONE);
  feed(3 * S, 8.2f);
  tick(3 * S);
  CHECK_EQ(last, REDRAW_CHANGE);
  for (uint32_t t = 4; t < 60; t++) {
    if (t % 10 == 0)
      feed(t * S, 8.2f);  // same readings: nothing to draw
    tick(t * S);
  }
  CHECK_EQ(draws, 2);
  policy.start_test(TestPattern::MIXED, 60 * S);
  feed(60 * S, 8.2f);
  tick(60 * S);
  CHECK_EQ(last, REDRAW_CHANGE);  // the test page at once
  for (uint32_t t = 61; t < 120; t++) {
    if (t % 10 == 0)
      feed(t * S, 8.2f);
    tick(t * S);
  }
  CHECK_EQ(draws, 3);
  tick(120 * S);
  CHECK_EQ(last, REDRAW_CHANGE);  // real colours back after 60 s
  CHECK_EQ(draws, 4);
  feed(130 * S, 8.3f);
  tick(130 * S);
  CHECK_EQ(last, REDRAW_CHANGE);  // a new value
  policy.request();
  tick(131 * S);
  CHECK_EQ(last, REDRAW_REQUEST);
  tick(132 * S);
  CHECK_EQ(last, REDRAW_NONE);
  CHECK_EQ(draws, 6);
}
