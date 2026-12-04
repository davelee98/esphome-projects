# CYD air dashboard specification

The page drawn by `components/cyd_dashboard` on the Guition ESP32-1732S019's
1.9" LCD: eight SEN65 readings on a 320x170 landscape screen, dark theme. The
values, bands and sensor-error rules are the same as esk1-air-epaper's
(`esk1-air-epaper/docs/aqi-dashboard-specification.md`); the layout, colours
and redraw rules are this device's own.

Section numbers are referenced from the source comments.

## 1. Scope

- One fixed page; no pages, scrolling or touch (the board has no touch panel).
- Readings come from the SEN65 through ESPHome's `sen6x`, every 60 s. A CO2
  sensor can be bound; the SEN65 has none, so its cell shows a placeholder.
- The page is drawn by plain C++ (`dashboard_render.cpp`) into the display's
  frame buffer. The same code renders the host-test PNGs, so those show
  exactly what the panel shows (RGB565 included).

## 2. Hardware

See `implementation-plan.md` section 3 for the schematic-checked pin map.
In short: ST7789 over SPI (SCK 12, MOSI 13, CS 10, DC 11, RST 1) at 40 MHz,
backlight on GPIO14 (PWM), SEN65 on I2C GPIO4/5 with external 4.7 kΩ
pull-ups, logs on UART0 through the CH340C.

## 3. Behaviour

### 3.1 Start-up

The first page is drawn on the first tick after boot, without waiting for the
sensor: placeholder `--` cells and the stamp `NO SAMPLE YET`. The SEN65's
first readings arrive about two minutes later (`sen6x` ignores the first
60 s). If none arrive within `startup_wait` (180 s), the header shows
`SENSOR MISSING`.

### 3.2 Header stamp

The header's right side shows when the newest SEN65 batch arrived, in local
time, upper case: `23 NOV 14:35`. It is the sample's time, not a clock: the
page is not repainted every minute. `-- --- --:--` means the batch arrived
before the clock was set (no Home Assistant or NTP sync yet). A sensor error
(section 4.4) replaces the stamp, in red.

### 3.3 Backlight

The backlight is a `monochromatic` light on GPIO14 with `RESTORE_AND_OFF`:
its brightness is kept across reboots, but it starts off. `cyd_dashboard`
switches it on (keeping the restored brightness) only once a page has
actually been drawn, so the panel's random power-on contents are never seen.
If no page can be drawn (the canvas is not 320x170: wrong rotation or
dimensions), the backlight stays off and the log says why on each attempt.
A backlight switched off from Home Assistant comes back on after a reboot,
once the first page is drawn.

### 3.4 Controls

| Control | Effect |
|---|---|
| Redraw button | Repaint now, even if nothing changed |
| Test Mixed / Test High buttons | The live readings in fixed state colours (4.2) for `test_page` (60 s); a new press restarts the time |
| Backlight light | On, off and brightness, from Home Assistant or the web page |
| BOOT, short press | Backlight 100% -> 50% -> 20% -> 100% (on, if it was off) |
| BOOT, hold 2 s | Test Mixed |

Test patterns recolour only cells holding a value; `--` and `----` keep their
real state, so a test page never shows a missing reading as a measurement.

- MIXED: PM2.5, PM10, PM1 high; VOC, NOx, HUM elevated; CO2, TEMP normal.
- HIGH: PM2.5, PM10, PM1, VOC high; NOx elevated; CO2, TEMP, HUM normal.

## 4. Values

### 4.1 Formatting

| Metric | Format | Notes |
|---|---|---|
| PM2.5, PM10, PM1 | `12.4` below 100, `124` from 100 up | tenths drawn small (5.2) |
| Temperature | `22.4`, always one decimal | °C, or °F if `temperature_unit: F`; no `-0.0` |
| Humidity | `46` | |
| VOC, NOx index | `125` | Sensirion index, 0-500 |
| CO2 | `612` | |

Rounding is half away from zero at the displayed precision. A value that does
not fit its field (5.2) is never clipped: the cell shows the overflow state.

### 4.2 Cell states

| State | Meaning |
|---|---|
| NORMAL | valid reading, normal band (or a metric without bands: TEMP, HUM) |
| ELEVATED | valid, elevated band |
| HIGH | valid, high band |
| PLACEHOLDER | never sampled yet, or an optional source not bound (CO2): `--` |
| FAULT | a bound source is stale, invalid, or the SEN65 is missing / failing: `--` |
| OVERFLOW | valid, but too wide for the field: `----` |

PM10 and PM1 take PM2.5's band; they have no bands of their own. Without a
usable PM2.5 they show NORMAL.

### 4.3 Bands and persistence

| Classifier | Enter elevated | Enter high | Leave elevated (below) | Leave high (below) |
|---|---|---|---|---|
| PM2.5 (µg/m³) | 15 | 35 | 12 | 30 |
| VOC index | 150 | 400 | 130 | 350 |
| NOx index | 20 | 300 | 15 | 250 |
| CO2 (ppm), off by default | 1000 | 1500 | 900 | 1300 |

Entry and exit thresholds give hysteresis. A change of band must hold for
`persistence` (3 min) before the cell changes colour; the first valid
reading after start-up, or after the source was lost, classifies at once.
These are project event levels, not official AQI breakpoints or health
limits.

### 4.4 Staleness and sensor errors

A reading older than `stale_after` (180 s) shows as FAULT. The header shows:

- `SENSOR MISSING`: `sen6x` failed set-up (not on the bus), or nothing has
  arrived by `startup_wait`;
- `SENSOR ERROR`: it reported before, now has no fresh reading and its reads
  fail.

While either shows, SEN65 cells without a usable reading are FAULT rather than
PLACEHOLDER. Warming up, or stale without read errors, is not an error.

## 5. Layout

Landscape 320x170, origin top left. Fonts are native Terminus 4.49.1 pixels,
never scaled: ter-u14n (8x14), ter-u16b (8x16 bold), ter-u28b (14x28 bold),
and a 30x12 `µg/m³` sprite from ter-u12n.

```
y 0-20    header
y 21      1 px rule, x 4..315
y 24-165  4 rows x 34 px, 2 px gaps (24 + 4*34 + 3*2 = 166; 4 px bottom margin)
x         2 columns x 154 px: 4 + 154 + 4 + 154 + 4 = 320
          row 1 (y 24)   PM2.5 | CO2
          row 2 (y 60)   PM10  | VOC
          row 3 (y 96)   PM1   | NOx
          row 4 (y 132)  TEMP  | HUM
```

### 5.1 Header

Title in ter-u16b from x = 4, text top y = 3. At most 16 glyphs (ASCII plus
°, µ, ³; checked at compile time); a longer title is cut to 13 glyphs and
`...`. The stamp or sensor error is right-aligned at x = 316. The widest
pair, a 16-glyph title (128 px) and `SENSOR MISSING` (112 px), leaves 72 px
between them.

### 5.2 Cells

Each cell is 154x34. From the left:

- state bar, 6 px wide, full height (section 6 says when);
- label in ter-u14n at x + 8, vertically centred;
- value right-aligned at the value edge, vertically centred on the large
  digits. PM and temperature draw their `.` and tenths in ter-u16b on the
  same baseline;
- unit starting on one edge per column, on the value's baseline (cell top +
  25; Terminus glyph boxes are whole cells, so it is the same for every
  value text). Left column: x + 116, where the 30 px PM sprite ends at
  x + 146; temperature's `°C` / `°F` (ter-u16b, 16 px) starts there too.
  Right column: x + 122, where `ppm` / `idx` (ter-u14n, 24 px) end at
  x + 146; humidity's `%` (ter-u16b, 8 px) starts there too. The PM sprite
  is drawn only beside a value or `----`.

Value edge = unit start - 6, so values end on the same edge down each
column: the left column's decimal points line up (PM below 100 and
temperature all have one 8 px tenths digit), and the right column's last
digits line up. Value field = value edge - (label end + 4).

| Cell | Label | Unit start | Field | Widest normal value | Width |
|---|---|---|---|---|---|
| PM2.5 | 40 | x + 116 | 58 | `1000` (top of the SEN65's range) | 56 |
| PM2.5 | | | | `99.9` | 28 + 16 = 44 |
| PM10 | 32 | x + 116 | 66 | `1000` | 56 |
| PM1 | 24 | x + 116 | 74 | `1000` | 56 |
| TEMP | 32 | x + 116 | 66 | `-12.3` (°F at -24.6 °C) | 42 + 16 = 58 |
| CO2 | 24 | x + 122 | 80 | `40000` | 70 |
| VOC, NOx | 24 | x + 122 | 80 | `500` | 42 |
| HUM | 24 | x + 122 | 80 | `100` | 42 |

Temperatures from -99.9 to 199.9 fit; anything wider (below -100) shows the
overflow state.

## 6. Colours

Written as 24-bit, shown as RGB565 (`color.h`); the host renders quantise the
same way.

| State | Cell | Bar | Label | Value and unit |
|---|---|---|---|---|
| NORMAL | #15181C | green #34C759 | #9AA0A6 | white |
| ELEVATED | #15181C | amber #FFB020 | #9AA0A6 | amber #FFB020 |
| HIGH | red #C62828 | none | #FFD7D7 | white |
| FAULT, OVERFLOW | #15181C | grey #5F6368 | #9AA0A6 | amber |
| PLACEHOLDER | #15181C | none | #9AA0A6 | grey #6B7075 |

Page background black. Header: title white, stamp #9AA0A6, sensor error red
#FF5252, rule #3C4043.

State is never carried by hue alone: NORMAL has white text, ELEVATED amber
text, HIGH a filled red cell. Green and amber bars look alike to red-green
colour-blind viewers; the text colour and the fill keep the states apart.
The placeholder grey on the cell is about 3.5:1, faint but legible, for a
state that lasts only until the first reading.

## 7. Redraw rules

`dashboard_redraw.h`. Once a second the component builds the page as it
would be drawn now and repaints when:

- nothing has been drawn yet (boot);
- the page differs from the one last drawn: any cell's state or text, the
  title, the stamp, its alert flag or the temperature unit (`same_page`,
  never a byte compare);
- the Redraw button was pressed.

A repaint sends the whole 108,800-byte frame (the driver's dirty box does not
compare pixels): about 22 ms of SPI at 40 MHz plus rendering, logged at
debug level per repaint. It blocks the main loop for that time, which is
acceptable at about one repaint a minute. The panel has no tearing-effect
line, so a top-to-bottom wipe may be visible.

A page that could not be drawn (wrong canvas) counts as drawn for this
comparison: the attempt is repeated when the page changes, not every second.

## 8. Configuration

```yaml
cyd_dashboard:
  id: dashboard
  display_id: lcd            # required
  time_id: ha_time           # required
  backlight_id: backlight    # optional, section 3.3
  sen6x_id: sen65            # optional, section 4.4
  title: INDOOR AIR          # up to 16 glyphs
  temperature_unit: C        # C or F
  sensors: {pm_2_5, pm_10_0, pm_1_0, voc_index, nox_index, temperature,
            humidity}        # required; co2 optional
  timing: {persistence: 3min, stale_after: 180s, startup_wait: 180s, test_page: 60s}
  bands: {pm_2_5: ..., voc: ..., nox: ..., co2: {enabled: false, ...}}
```

The display must be (checked at compile time):

- `platform: mipi_spi` with `lambda: id(dashboard).draw(it);` and no pages
  (without a lambda, mipi_spi drops its buffer and shows a test card);
- `color_depth: 16`;
- a full buffer: `buffer_size` left out with `psram:` configured, or 100%;
- `update_interval: never` and `auto_clear_enabled: false`.

## 9. Testing

`python tools/run_host_tests.py` builds the model, redraw policy, renderer
and assets on the host (zig c++ through uv, or clang++ / g++), runs the
tests, checks every glyph against the Terminus BDFs byte for byte, and writes
the scenario renders to `output/cyd-render/` (PNG, and @3x for review).
