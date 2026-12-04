#include "dashboard_redraw.h"

#include <cstring>

namespace esphome::cyd_dashboard {

bool same_page(const Snapshot &a, const Snapshot &b) {
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    if (a.cells[i].state != b.cells[i].state || strcmp(a.cells[i].text, b.cells[i].text) != 0)
      return false;
  }
  return strcmp(a.title, b.title) == 0 && strcmp(a.stamp, b.stamp) == 0 && a.stamp_alert == b.stamp_alert &&
         a.fahrenheit == b.fahrenheit;
}

void RedrawPolicy::start_test(TestPattern pattern, uint32_t now_ms) {
  this->test_ = pattern;
  this->test_since_ms_ = now_ms;
}

TestPattern RedrawPolicy::test_pattern(uint32_t now_ms) {
  if (this->test_ != TestPattern::NONE && static_cast<uint32_t>(now_ms - this->test_since_ms_) >= this->test_ms_)
    this->test_ = TestPattern::NONE;
  return this->test_;
}

uint8_t RedrawPolicy::check(const Snapshot &latest) const {
  uint8_t reasons = REDRAW_NONE;
  if (!this->has_drawn_)
    reasons |= REDRAW_BOOT;
  else if (!same_page(latest, this->drawn_))
    reasons |= REDRAW_CHANGE;
  if (this->requested_)
    reasons |= REDRAW_REQUEST;
  return reasons;
}

void RedrawPolicy::on_drawn(const Snapshot &page) {
  this->drawn_ = page;
  this->has_drawn_ = true;
  this->requested_ = false;
}

}  // namespace esphome::cyd_dashboard
