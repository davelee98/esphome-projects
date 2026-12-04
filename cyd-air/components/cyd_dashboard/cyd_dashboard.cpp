#include "cyd_dashboard.h"

#include <cstdio>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::cyd_dashboard {

static const char *const TAG = "cyd_dashboard";

static void reasons_text(uint8_t r, char *out, size_t size) {
  snprintf(out, size, "%s%s%s", (r & REDRAW_BOOT) ? "boot " : "", (r & REDRAW_CHANGE) ? "change " : "",
           (r & REDRAW_REQUEST) ? "request " : "");
  size_t n = strlen(out);
  if (n > 0)
    out[n - 1] = '\0';  // trailing space
}

void CydDashboard::set_bands(Metric classifier, bool enabled, float enter_yellow, float enter_red, float leave_yellow,
                             float leave_red) {
  Bands b{enabled, enter_yellow, enter_red, leave_yellow, leave_red};
  switch (classifier) {
    case Metric::PM2_5:
      this->model_config_.pm2_5 = b;
      break;
    case Metric::VOC:
      this->model_config_.voc = b;
      break;
    case Metric::NOX:
      this->model_config_.nox = b;
      break;
    case Metric::CO2:
      this->model_config_.co2 = b;
      break;
    default:
      break;
  }
}

void CydDashboard::setup() {
  this->model_.configure(this->model_config_);
  this->boot_ms_ = millis();
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    sensor::Sensor *s = this->sensors_[i];
    if (s == nullptr)
      continue;
    Metric m = static_cast<Metric>(i);
    s->add_on_state_callback([this, m](float value) { this->on_sample_(m, value); });
  }
  this->set_interval("tick", 1000, [this]() { this->tick_(); });
}

void CydDashboard::dump_config() {
  ESP_LOGCONFIG(TAG,
                "CYD air dashboard:\n"
                "  Title       : %s\n"
                "  Temperature : %s\n"
                "  CO2         : %s\n"
                "  Persistence : %u s, stale after %u s, startup wait %u s\n"
                "  Backlight   : %s",
                this->title_.c_str(), this->model_config_.fahrenheit ? "F" : "C",
                this->model_config_.co2_configured
                    ? (this->model_config_.co2.enabled ? "bound, classified" : "bound, not classified")
                    : "not bound",
                (unsigned) (this->model_config_.persistence_ms / 1000),
                (unsigned) (this->model_config_.stale_after_ms / 1000), (unsigned) (this->startup_wait_ms_ / 1000),
                this->backlight_ != nullptr ? "switched on after the first page" : "not managed");
}

void CydDashboard::request_redraw() {
  ESP_LOGI(TAG, "Redraw requested");
  this->redraw_.request();
}

void CydDashboard::show_test_pattern(TestPattern pattern) {
  ESP_LOGI(TAG, "Test page '%s': real readings in test colours for a while", test_pattern_name(pattern));
  this->redraw_.start_test(pattern, millis());
}

void CydDashboard::on_sample_(Metric metric, float value) {
  uint32_t now = millis();
  this->model_.on_sample(metric, value, now);
  if (metric != Metric::CO2) {
    // The header stamp is the newest SEN65 batch's wall-clock time, taken when
    // it arrives; with no clock it stays unknown rather than guessed.
    this->sample_seen_ = true;
    int64_t epoch = 0;
    if (this->clock_ != nullptr) {
      ESPTime t = this->clock_->now();
      if (t.is_valid())
        epoch = (int64_t) t.timestamp;
    }
    this->sample_epoch_ = epoch;
  }
}

void CydDashboard::format_stamp_(char *out, size_t size) const {
  if (!this->sample_seen_) {
    snprintf(out, size, "NO SAMPLE YET");
    return;
  }
  if (this->sample_epoch_ > 0) {
    ESPTime t = ESPTime::from_epoch_local((time_t) this->sample_epoch_);
    if (t.is_valid() && t.strftime(out, size, "%d %b %H:%M") > 0) {
      for (char *c = out; *c; c++)
        if (*c >= 'a' && *c <= 'z')
          *c -= 'a' - 'A';
      return;
    }
  }
  // No clock (no Home Assistant or NTP sync) when the sample arrived.
  snprintf(out, size, "-- --- --:--");
}

// sen6x marks itself failed when set-up cannot reach the sensor (absent at
// boot), and sets a warning when reads fail (unplugged later).
const char *CydDashboard::sensor_error_(uint32_t now_ms) const {
  const Component *c = this->sensor_component_;
  return sensor_error(c != nullptr && c->is_failed(), c != nullptr && c->status_has_warning(),
                      this->model_.sen65_fresh(now_ms), this->model_.sen65_seen(),
                      static_cast<uint32_t>(now_ms - this->boot_ms_) >= this->startup_wait_ms_);
}

void CydDashboard::build_latest_(uint32_t now_ms) {
  const char *error = this->sensor_error_(now_ms);
  if (error != this->last_error_) {
    if (error != nullptr) {
      ESP_LOGW(TAG, "SEN65 %s: its cells show as faulted until it reports again",
               strcmp(error, "SENSOR MISSING") == 0 ? "missing (not detected, or never reported)"
                                                    : "not responding");
    } else if (this->last_error_ != nullptr) {
      ESP_LOGI(TAG, "SEN65 reporting again");
    }
    this->last_error_ = error;
  }
  this->model_.set_sen65_fault(error != nullptr);
  this->model_.build(now_ms, &this->latest_);
  apply_test_pattern(this->redraw_.test_pattern(now_ms), &this->latest_);
  snprintf(this->latest_.title, sizeof(this->latest_.title), "%s", this->title_.c_str());
  if (error != nullptr) {
    snprintf(this->latest_.stamp, sizeof(this->latest_.stamp), "%s", error);
    this->latest_.stamp_alert = true;
  } else {
    this->format_stamp_(this->latest_.stamp, sizeof(this->latest_.stamp));
  }
}

void CydDashboard::tick_() {
  uint32_t now = millis();
  this->build_latest_(now);
  uint8_t reasons = this->redraw_.check(this->latest_);
  if (reasons == REDRAW_NONE)
    return;

  char why[32];
  reasons_text(reasons, why, sizeof(why));
  ESP_LOGD(TAG, "Repainting (%s), stamp %s", why, this->latest_.stamp);
  for (size_t i = 0; i < METRIC_COUNT; i++) {
    ESP_LOGV(TAG, "  %-5s %-6s %s", metric_name(static_cast<Metric>(i)), this->latest_.cells[i].text,
             state_name(this->latest_.cells[i].state));
  }

  this->pending_ = this->latest_;
  this->drew_page_ = false;
  uint32_t start = millis();
  this->display_->update();  // runs the display's lambda, which calls draw()
  uint32_t took = millis() - start;
  // Marked as drawn even if draw() refused the canvas: the attempt is
  // repeated only when the page changes, not every second.
  this->redraw_.on_drawn(this->pending_);

  if (!this->drew_page_)
    return;
  ESP_LOGD(TAG, "Page drawn in %u ms (render + flush)", (unsigned) took);
  // The backlight stays off until something is on screen (section 3.3).
  if (!this->backlight_done_ && this->backlight_ != nullptr) {
    this->backlight_done_ = true;
    auto call = this->backlight_->make_call();
    call.set_state(true);  // keeps the restored brightness
    call.perform();
    ESP_LOGI(TAG, "First page on screen; backlight on");
  }
}

void CydDashboard::put_pixel_(void *context, int x, int y, Rgb color) {
  static_cast<display::Display *>(context)->draw_pixel_at(x, y, Color(color.r, color.g, color.b));
}

void CydDashboard::draw(display::Display &it) {
  if (it.get_width() != CANVAS_WIDTH || it.get_height() != CANVAS_HEIGHT) {
    // A wrong rotation or size: draw nothing rather than a clipped page. The
    // backlight stays off, so this log line is the only sign.
    ESP_LOGW(TAG, "Canvas is %dx%d, not the %dx%d landscape page; check the display's rotation / dimensions",
             it.get_width(), it.get_height(), CANVAS_WIDTH, CANVAS_HEIGHT);
    return;
  }
  Raster r{&it, &CydDashboard::put_pixel_, it.get_width(), it.get_height()};
  draw_dashboard(r, this->pending_);
  this->drew_page_ = true;
}

}  // namespace esphome::cyd_dashboard
