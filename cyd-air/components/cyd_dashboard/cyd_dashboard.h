#pragma once

// The CYD air dashboard component (docs/cyd-dashboard-specification.md): binds
// the sensors and the clock to the value model, checks once a second whether
// the page changed, and repaints the LCD through the display's lambda when it
// did. The page, model and redraw policy are plain C++ in dashboard_*.h
// (tested on a host); this file is the ESPHome glue.
//
//   sensor callbacks -> Model (latest)              never draws
//   1 s tick         -> RedrawPolicy.check()        repaint needed?
//                    -> display->update()
//   display lambda   -> CydDashboard::draw(it)      draws pending_
//   after the first page drawn                      backlight on

#include "esphome/components/display/display.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/component.h"

#include "dashboard_model.h"
#include "dashboard_redraw.h"
#include "dashboard_render.h"

#include <string>

namespace esphome::cyd_dashboard {

class CydDashboard : public Component {
 public:
  void set_display(display::Display *display) { this->display_ = display; }
  void set_time(time::RealTimeClock *clock) { this->clock_ = clock; }
  // The light to switch on once the first page is on screen (section 3.3).
  void set_backlight(light::LightState *backlight) { this->backlight_ = backlight; }
  // The sen6x component, to tell a missing or failing sensor (shown in the
  // header) from one still warming up.
  void set_sensor_component(Component *component) { this->sensor_component_ = component; }
  void set_title(const std::string &title) { this->title_ = title; }
  void set_sensor(Metric metric, sensor::Sensor *s) {
    this->sensors_[metric_index(metric)] = s;
    if (metric == Metric::CO2)
      this->model_config_.co2_configured = s != nullptr;
  }
  void set_fahrenheit(bool f) { this->model_config_.fahrenheit = f; }
  // classifier: PM2_5, VOC, NOX or CO2.
  void set_bands(Metric classifier, bool enabled, float enter_yellow, float enter_red, float leave_yellow,
                 float leave_red);
  void set_timing(uint32_t persistence_ms, uint32_t stale_after_ms, uint32_t startup_wait_ms, uint32_t test_ms) {
    this->model_config_.persistence_ms = persistence_ms;
    this->model_config_.stale_after_ms = stale_after_ms;
    this->startup_wait_ms_ = startup_wait_ms;
    this->redraw_.set_test_duration(test_ms);
  }

  // Redraw button: repaint now even if nothing changed.
  void request_redraw();
  // Test Mixed / Test High: the real readings in the pattern's colours
  // (dashboard_model.h), for the test duration; then the real colours return.
  void show_test_pattern(TestPattern pattern);

  // Called from the display's lambda: `lambda: id(dashboard).draw(it);`.
  void draw(display::Display &it);

  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

 protected:
  void tick_();
  void on_sample_(Metric metric, float value);
  void build_latest_(uint32_t now_ms);
  void format_stamp_(char *out, size_t size) const;
  // "SENSOR MISSING", "SENSOR ERROR" or nullptr.
  const char *sensor_error_(uint32_t now_ms) const;
  static void put_pixel_(void *context, int x, int y, Rgb color);

  display::Display *display_{nullptr};
  time::RealTimeClock *clock_{nullptr};
  light::LightState *backlight_{nullptr};
  Component *sensor_component_{nullptr};
  uint32_t boot_ms_{0};
  uint32_t startup_wait_ms_{180000};
  const char *last_error_{nullptr};
  sensor::Sensor *sensors_[METRIC_COUNT]{};
  std::string title_{"INDOOR AIR"};
  ModelConfig model_config_;

  Model model_;
  RedrawPolicy redraw_;
  Snapshot latest_{};
  Snapshot pending_{};  // what draw() paints

  bool drew_page_{false};      // draw() painted a page during the current update
  bool backlight_done_{false};  // the backlight was switched on after the first page

  bool sample_seen_{false};
  int64_t sample_epoch_{0};  // newest SEN65 batch's wall-clock time, 0 if no clock then
};

}  // namespace esphome::cyd_dashboard
