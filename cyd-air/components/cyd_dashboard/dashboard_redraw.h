#pragma once

// Redraw policy for the CYD air dashboard (docs/cyd-dashboard-specification.md
// section 7). Pure logic: given the time and the page as it would be drawn
// now, it says whether to repaint the LCD, and keeps the test-page timer.
//
// An LCD repaint is cheap and cannot fail the way an e-paper upload can, so
// there is no guard, deadline or retry: the screen is repainted whenever what
// it shows would change, and on request.

#include <cstdint>

#include "dashboard_model.h"

namespace esphome::cyd_dashboard {

// True if the two pages draw the same pixels: every cell's state and text,
// the title, the stamp, its alert flag and the temperature unit. Never a
// memcmp: `raw` is a float and the char arrays have undefined tails.
bool same_page(const Snapshot &a, const Snapshot &b);

// Why a repaint happens; several can be merged.
enum RedrawReason : uint8_t {
  REDRAW_NONE = 0,
  REDRAW_BOOT = 1u << 0,     // first page after start-up
  REDRAW_CHANGE = 1u << 1,   // the page differs from the one on screen
  REDRAW_REQUEST = 1u << 2,  // Redraw button
};

class RedrawPolicy {
 public:
  static constexpr uint32_t DEFAULT_TEST_MS = 60u * 1000u;

  void set_test_duration(uint32_t ms) { this->test_ms_ = ms; }

  // Redraw button: repaint once even if nothing changed.
  void request() { this->requested_ = true; }

  // Test Mixed / Test High: the pattern applies from now for the test
  // duration; a new press (same or other pattern) restarts the timer.
  void start_test(TestPattern pattern, uint32_t now_ms);
  // The pattern to draw at now_ms: NONE once the timer has run out.
  TestPattern test_pattern(uint32_t now_ms);

  // Once per tick, with the page as it would be drawn now. Returns the
  // reasons to repaint, or REDRAW_NONE.
  uint8_t check(const Snapshot &latest) const;
  // The page went to the screen (or the attempt was made): later checks
  // compare against it, and a pending request is spent.
  void on_drawn(const Snapshot &page);

  bool has_drawn() const { return this->has_drawn_; }
  const Snapshot &drawn() const { return this->drawn_; }

 protected:
  uint32_t test_ms_{DEFAULT_TEST_MS};
  TestPattern test_{TestPattern::NONE};
  uint32_t test_since_ms_{0};

  bool requested_{false};
  bool has_drawn_{false};
  Snapshot drawn_{};
};

}  // namespace esphome::cyd_dashboard
