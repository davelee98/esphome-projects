# cyd-air implementation plan

SEN65 air quality on the Guition ESP32-1732S019 (ESP32-S3, built-in 1.9"
170x320 ST7789 IPS LCD). It mirrors `esk1-air-epaper`: the same value model,
sensor handling and dashboard content, but drawn on the board's own LCD with
ESPHome's built-in display driver instead of a BLE e-paper label.

Decisions: landscape 320x170, dark theme, an independent copy of the
dashboard code (no shared directory with esk1-air-epaper).

**Update, after the first implementation:** the custom `cyd_dashboard`
component described below (model, renderer, redraw policy, generated fonts,
host tests) was built, then replaced with ESPHome's own components: BDF fonts
through `font:`, `color:`, `timeout` filters, `analog_threshold` bands and a
display lambda redrawn every second. An LCD can repaint at any time, so the
refresh scheduling and persistence the e-paper needed are gone. The
`timezone_select` component was removed too: the device uses Home
Assistant's timezone, with a UTC offset and daylight-saving fallback set on
its web page. The current
design is `docs/cyd-dashboard-specification.md`; the hardware sections here
still apply. The component version is in git history.

## 1. What carries over and what changes

| | esk1-air-epaper | cyd-air |
|---|---|---|
| Controller | ESP32-C6 (ESK-1) | ESP32-S3-WROOM-1 N16R8 (16 MB flash, 8 MB octal PSRAM) |
| Display | 4.2" 400x300 BWRY e-paper over BLE (`opendisplay`) | Built-in 1.9" 170x320 ST7789 over SPI, ESPHome `mipi_spi` (`model: ST7789V`) |
| Value model (bands, hysteresis, persistence, staleness, sensor errors, formatting) | `dashboard_model.*` | Copied almost unchanged |
| Refresh policy | `dashboard_scheduler.*`: routine, heartbeat, 15 min guard, retries | Replaced by a small redraw policy (section 4.2) |
| Renderer | 1-bit Terminus, 4 inks | Same raster primitives and Terminus glyphs, RGB565 colours, new layout |
| Header stamp | time of the newest SEN65 sample, "DD MMM HH:MM" | Same |
| BLE (tracker, ble_client, BLE Name, Label MAC) | yes | removed |
| `+3V3_CTRL` accessory power switch | GPIO4 | removed; SEN65 on the header's 3.3 V |
| Refresh E-Paper button | yes | becomes Redraw (forces a full repaint) |
| `timezone_select`, `ha_time` + `sntp_time`, web server, captive portal, OTA, `wifi_signal`, sen6x block, `min_version: 2026.11.0` | yes | copied as is |
| Entry-point split (API key and AP password only in the entry point) | yes | same |

## 2. Directory layout

```
cyd-air/
  cyd-air.yaml                 entry point: local components, API key, AP password
  cyd-air.base.yaml            the device
  examples/device-builder.yaml GitHub package + components
  components/
    cyd_dashboard/             __init__.py, cyd_dashboard.{h,cpp},
                               dashboard_model.*, dashboard_redraw.*,
                               dashboard_render.*, dashboard_assets.*,
                               color.h (replaces opendisplay/ink.h)
    timezone_select/           copied unchanged
  fonts/                       Terminus 4.49.1 BDFs (ter-u14n, ter-u16b,
                               ter-u28b; drop the unused sizes), OFL.TXT,
                               SOURCE.txt, pm-units.png/.h, display-glyphs.json
  tools/build_display_fonts.py new sizes and glyph sets
  tools/run_host_tests.py      sources: model, redraw, render, assets only
                               (no od_config, od_session, scheduler);
                               renders to output/cyd-render/
  tests/host/                  test_model, test_redraw (replaces
                               test_scheduler), test_render, test_config,
                               test_main, test_util
  docs/cyd-dashboard-specification.md   layout, colours, redraw rules
```

The component is named `cyd_dashboard` (namespace `esphome::cyd_dashboard`)
so it cannot collide with `aqi_dashboard`. The font check in
`run_host_tests.py` (every glyph row against the BDF sources) must cover the
new sizes.

## 3. Hardware (confirmed against the board schematic)

Source: `ESP32-1732S019-LCM-V1.0 Schematic.jpg` and the Guition
specification PDF (kept in the CAD repo, `cyd-sen65/`).

### LCD (connector P3, ST7789)

| Signal | GPIO | Note |
|---|---|---|
| DC (`TFT_RS`) | 11 | |
| CS | 10 | |
| SCK | 12 | |
| MOSI (`TFT_SDI`) | 13 | the spec PDF mislabels it "MISO" |
| RST | 1 | |
| Backlight | 14 | AO3402 MOSFET gate, 10 kΩ pull-down (R5): high = on; `ledc` PWM dims it |

P3 has no TE (tearing-effect) line, so updates cannot be synchronised to the
panel's refresh. MOSI and DC are not on the S3's FSPI IOMUX pins, so the bus
goes through the GPIO matrix: 40 MHz is the practical ceiling.

### SEN65 (header P1)

| SEN65 | Board |
|---|---|
| pin 1 VDD | P1-11, 3.3V-ESP |
| pin 2 GND | P1-12, GND |
| pin 3 SDA | P1-10, GPIO4 |
| pin 4 SCL | P1-9, GPIO5 |

**Breakout power.** Some SEN65 breakout boards feed the sensor from a
switched 3V3 input that is not brought out on their GPIO header. Wiring only
the header's 3.3 V leaves the sensor unpowered: SDA and SCL still idle at
3.3 V (the S3's pull-ups hold them), yet the scan finds nothing, at any bus
speed or with SDA/SCL swapped. Feed P1-11 to the breakout's switched-3V3
input, or straight to the sensor's VDD.

The board has no pull-ups on GPIO4/5 (R6 serves only the unfitted touch
connector). The S3's internal pull-ups (about 45 kΩ) are too weak for a
cabled sensor at 100 kHz: the bus may scan fine and then fail reads now and
then, which the model shows as SENSOR ERROR. **Fit 4.7 kΩ from SDA and SCL
to 3.3V-ESP as part of the build**, at the board end of the cable. (Unchecked:
whether the SEN65 has its own pull-ups; external ones are harmless either way.)

3.3V-ESP comes from its own AMS1117 (U3), separate from the LCD and USB
serial rail (U1). It now also feeds the SEN65; at Wi-Fi peaks it dissipates
roughly 0.7 W, which is within its rating but makes it warm. Worth keeping in
mind for the enclosure.

### Other

- BOOT button: GPIO0, active low, 10 kΩ pull-up (R2). A strapping pin, so
  `ignore_strapping_warning: true`.
- USB goes only through a CH340C to U0TXD/U0RXD; the S3's native USB pins
  (GPIO19/20) are on header P1, not the connector. ESPHome's S3 logger
  defaults to USB_SERIAL_JTAG, so the logger must be set to UART0 or no logs
  reach the USB port.
- Octal PSRAM uses GPIO35-37, which are free on this board.

### Base YAML sketch

```yaml
esp32:
  variant: esp32s3
  flash_size: 16MB
  framework:
    type: esp-idf

psram:
  mode: octal
  speed: 80MHz

logger:
  hardware_uart: UART0          # the CH340C; not USB_SERIAL_JTAG

spi:
  clk_pin: GPIO12
  mosi_pin: GPIO13

i2c:
  - id: i2c_bus
    sda: GPIO4                  # 4.7 kΩ external pull-ups fitted
    scl: GPIO5
    frequency: 100kHz

output:
  - platform: ledc
    id: backlight_pwm
    pin: GPIO14

light:
  - platform: monochromatic
    id: backlight
    name: Backlight
    output: backlight_pwm
    # Brightness survives a reboot, but the light starts off: cyd_dashboard
    # turns it on only once a page has actually been drawn, so uninitialised
    # GRAM is never seen.
    restore_mode: RESTORE_AND_OFF

display:
  - platform: mipi_spi
    id: lcd
    model: ST7789V
    cs_pin: GPIO10
    dc_pin: GPIO11
    reset_pin: GPIO1
    data_rate: 40MHz
    color_depth: 16
    buffer_size: 100%           # one writer call per frame; needs PSRAM
    invert_colors: true
    # Orientation and offset: one of the step-1 variants below.
    auto_clear_enabled: false
    update_interval: never      # cyd_dashboard calls update()
    lambda: id(dashboard).draw(it);

binary_sensor:
  - platform: gpio
    pin:
      number: GPIO0
      inverted: true
      ignore_strapping_warning: true
    name: Boot Button
    # short press: cycle backlight brightness; long press: Test Mixed
```

### Step-1 orientation variants (try in order, keep the one that works)

`mipi_spi` takes explicit dimensions as is, and with a `transform` the
dimensions are the size after rotation, so it is not certain which form puts
the 35 px offset on the right axis:

- A: `dimensions: {width: 170, height: 320, offset_width: 35}` plus
  `rotation: 90` (or 270).
- B: `dimensions: {width: 320, height: 170, offset_height: 35}` plus
  `transform: {swap_xy: true, mirror_x: ..., mirror_y: ...}`.

Checklist for the test lambda: a 1 px border on all four edges (offset and
size), an arrow pointing up (rotation), red/green/blue swatches (`color_order`
RGB vs BGR) and black/white (inversion).

## 4. Dashboard component (`cyd_dashboard`)

### 4.1 Glue

- Sensor callbacks feed the Model; a 1 s tick builds the latest snapshot.
- The redraw policy (4.2) decides; on yes, the tick calls
  `display->update()`, whose lambda (`id(dashboard).draw(it);`) draws the
  snapshot through `draw_pixel_at`.
- Implementation note: the display has that one-line lambda rather than none.
  In ESPHome 2026.11, `mipi_spi` without a lambda or pages drops its frame
  buffer and shows its test card, and the test card takes precedence over any
  writer a component sets, so a lambda is the only supported way in.
- The first frame is drawn at boot without waiting (placeholder `--` cells,
  stamp "NO SAMPLE YET").
- Backlight rule: it stays off unless something has been drawn on the
  screen. The component turns it on with `make_call().set_state(true)`
  (keeping the restored brightness) only after `draw_` has actually drawn a
  page. If `draw_` refuses the canvas (wrong size or orientation), the
  backlight stays off and the problem shows only as a log warning, repeated
  on each attempt; step 1 relies on the logs for that. The step-1 test
  lambda turns the backlight on itself, since it is not cyd_dashboard.
  Consequence of `RESTORE_AND_OFF` plus this turn-on: a backlight switched
  off from Home Assistant comes back on after a reboot once the first page
  is drawn.
- `startup_wait` still decides when a silent SEN65 becomes SENSOR MISSING,
  as before.
- `draw_` checks the canvas is exactly 320x170 and refuses to draw
  otherwise (as esk1 refuses anything but 400x300), so a wrong rotation
  shows up as a log warning instead of a clipped page.
- Model: kept as is: bands and hysteresis, 3 min persistence (stops colour
  flicker), staleness, SENSOR MISSING / SENSOR ERROR, overflow `----`,
  placeholder and fault `--`.
- Header stamp kept from esk1: the newest sample's time "DD MMM HH:MM",
  "-- --- --:--" when no clock was set at the time, "NO SAMPLE YET" before
  any sample. There is no live clock, so no per-minute redraw.

### 4.2 Redraw policy (`dashboard_redraw.*`, plain C++, host-tested)

- `same_page(a, b)` compares what is drawn: each cell's state and text,
  title, stamp, `stamp_alert`, `fahrenheit`, and the test pattern. Never
  `memcmp` (float `raw` and uninitialised `char[]` tails give false
  differences).
- Redraw when the page differs from the last one drawn, on boot, and on the
  Redraw button (forced).
- Test Mixed / Test High: shown at once, kept for 60 s, then the real colours
  return. A new press restarts the 60 s.
- Tests in `test_redraw.cpp` replace `test_scheduler.cpp`.

### 4.3 Cost of a redraw

`mipi_spi`'s dirty box only grows and does not compare pixels, so a page
drawn from a full-canvas fill sends the whole frame: 108,800 bytes, about
22 ms at 40 MHz (87 ms at the default 10 MHz). The SPI write is synchronous
and blocks the loop for that time. That is acceptable for redraws that happen
about once a minute at most. Without a TE line a top-to-bottom wipe may be
visible; also acceptable. The 22 ms is the SPI transfer alone: rendering adds
about 100k `draw_pixel_at` calls with colour conversion into the PSRAM
buffer, and the flush may add a bounce-buffer copy. Measure render plus
flush together in step 1 and log the total on each redraw (debug level).

### 4.4 YAML and validation

Keeps `title`, `temperature_unit`, `sensors`, `bands` and
`timing.persistence` / `stale_after` / `startup_wait`. Drops `routine`,
`heartbeat`, `guard` and `deadbands` (they only protected the e-paper). Adds
`backlight_id` (the light turned on after the first frame).

Final validation of `display_id` (`cv.use_id(display.Display)`; the
`mipi_spi` class is a template, so the check reads the display's config):

- `platform: mipi_spi`, `lambda: id(dashboard).draw(it);`, no `pages`;
- `update_interval: never` and `auto_clear_enabled: false`;
- `color_depth` 16 (8-bit would ruin the palette); compare after `str()`,
  since the validated type is unchecked;
- a full buffer: `buffer_size` absent with `psram:` present (mipi_spi then
  defaults to 100%), or a validated value >= 1.0 (the key validates to a
  float, not "100%"). Below that the writer runs once per slice;
- `psram:` present (the 108 KB buffer needs it).

Read the validated forms once in a step-4 test compile before relying on
them.

Title: up to 16 glyphs, as in esk1 (16 x 8 px = 128 px in ter-u16b, next to
at most 112 px of "SENSOR MISSING": 248 of 320 px). The same limit in
`__init__.py`, the renderer and the `Snapshot` comment.

## 5. Layout, landscape 320x170

Terminus cell sizes: ter-u14n 8x14, ter-u16b 8x16, ter-u28b 14x28.

```
y 0-20    header: title (ter-u16b, white) at x=4; stamp (ter-u16b, grey) or
          red SENSOR ERROR / SENSOR MISSING right-aligned at x=316
y 21      1 px rule, dark grey
y 24-165  4 rows x 34 px, 2 px gaps (24 + 4*34 + 3*2 = 166; 4 px bottom margin)
x         2 columns x 154 px: 4 + 154 + 4 + 154 + 4 = 320
          row 1  PM2.5 | CO2
          row 2  PM10  | VOC
          row 3  PM1   | NOx
          row 4  TEMP  | HUM
```

Cell, left to right: 6 px state bar; label in ter-u14n (grey) at x+8; value
right-aligned in ter-u28b, PM and temperature tenths in ter-u16b on the same
baseline; unit on the value baseline, starting at x+116 in the left column
and x+122 in the right, so decimal points (left) and last digits (right)
line up down each column.

Units: PM uses the existing "ug/m3" sprite (30 px, Terminus 6x12); CO2 "ppm"
and VOC/NOx "idx" in ter-u14n (24 px); temperature "°C"/"°F" and humidity "%"
in ter-u16b.

Worst cases (value field = unit start - 6 - label end - 4):

| Cell | Label | Unit | Field | Worst value | Width |
|---|---|---|---|---|---|
| PM2.5 | 40 | 30 | 58 | "1000" (PM drops tenths from 100 up, `format_value`) | 56 |
| PM2.5 | | | | "99.9" | 28 + 16 = 44 |
| CO2 | 24 | 24 | 80 | "40000" | 70 |
| VOC / NOx | 24 | 24 | 80 | "500" | 42 |
| TEMP (°F) | 32 | 16 | 66 | "-12.3" | 42 + 16 = 58 |
| HUM | 24 | 8 | 80 | "100" | 42 |

PM2.5 has 2 px to spare: `value_fits` tests pin these worst cases, and
anything wider shows the overflow `----` as before.

## 6. Dark palette (RGB565)

Colours are given as 24-bit and quantised to RGB565 (`color.h`); the host
renders apply the same quantisation so they match the panel.

| State | Cell | Bar (6 px) | Value |
|---|---|---|---|
| Normal | #15181C | green #34C759 | white |
| Elevated | #15181C | amber #FFB020 | amber #FFB020 |
| High | red #C62828 fill | none | white |
| Fault / overflow | #15181C | grey #5F6368 | amber `--` / `----` |
| Placeholder (starting, no CO2) | #15181C | none | grey #6B7075 `--` |

State is never carried by hue alone: Normal is white text, Elevated amber
text, High a filled red cell. That keeps the three apart for red-green
colour-blind viewers, who see green and amber bars as similar.

Units are drawn in the value's colour, as in esk1. Background pure black
(blends with the bezel). Labels #9AA0A6. Header title white, stamp #9AA0A6,
sensor error red #FF5252.

The placeholder grey on the cell colour is about 3.5:1: legible but faint,
acceptable for a transient state. Check it, and the whole palette, on the
panel in step 5.

## 7. Render examples

`run_host_tests.py` renders each scenario with the device's own renderer,
RGB565-quantised, to `output/cyd-render/<scenario>.png` plus `@3x`: normal,
mixed, high, starting, stale, sensor_missing, long title, Fahrenheit,
overflow, PM worst case ("1000"). The existing PPM-to-PNG writer becomes RGB.
The renders are also gathered on one review page, optionally inside a
device-bezel frame.

## 8. Build order

1. Base YAML with a test lambda (section 3 checklist): settle orientation,
   offset, colour order and inversion; measure the update time at 40 MHz;
   confirm the SEN65 at 0x6B with the external pull-ups; confirm logs on
   the USB port.
2. Copy `timezone_select`; port the model and its tests, swapping `ink.h`
   for `color.h`.
3. Write `cyd-dashboard-specification.md`; fetch the Terminus BDFs and extend
   the font generator; write the renderer, redraw policy and host tests;
   review the renders.
4. Component glue and `__init__.py` with the final validation; entry point
   and Device Builder example.
5. `uvx esphome@2026.11.0 compile cyd-air.yaml` from PowerShell; flash;
   compare the panel with the renders.
6. Add the project to the root README.

## 9. Out of scope for now

- Night dimming or a backlight schedule: the Backlight light is exposed to
  Home Assistant, so an automation can do it. On-device dimming can follow.
- Shared code with esk1-air-epaper.
