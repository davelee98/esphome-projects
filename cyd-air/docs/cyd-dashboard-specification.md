# CYD air dashboard specification

The page drawn on the Guition ESP32-1732S019's 1.9" LCD: eight SEN65 readings on a 320x170 landscape screen, dark theme. The
values, bands and sensor-error rules follow esk1-air-epaper's
(`esk1-air-epaper/docs/aqi-dashboard-specification.md`), with these
differences: no 3-minute persistence (4.3); a band keeps its state across a
stale gap instead of restarting (4.3); a source that has reported but never
validly is FAULT, not a placeholder (4.2); and a reading counts as fresh when
it is not NaN, whether or not it is in range (4.4). The layout, colours and
update rules are this device's own.

The page is built from ESPHome's own components, all in `cyd-air.base.yaml`:
Terminus bitmap fonts (`font:`), the palette (`color:`), a `timeout` filter
for stale readings, `analog_threshold` binary sensors for the colour bands,
and one display lambda that draws the page. Section numbers are referenced
from the lambda's comments.

## 1. Scope

- One fixed page; no pages, scrolling or touch (the board has no touch panel).
- Readings come from the SEN65 through ESPHome's `sen6x`, every 60 s. The
  SEN65 has no CO2 channel, so the CO2 cell shows a placeholder; the lambda
  marks where to put a CO2 sensor's id to show one.
- An LCD repaints at any time without cost or wear, so the page is redrawn
  as soon as anything on it changes, at most once a second, and every 30 s
  regardless (section 7).

## 2. Hardware

See `implementation-plan.md` section 3 for the schematic-checked pin map.
In short: ST7789 over SPI (SCK 12, MOSI 13, CS 10, DC 11, RST 1) at 40 MHz,
backlight on GPIO14 (PWM), SEN65 on I2C GPIO4/5 with external 4.7 kΩ
pull-ups, logs on UART0 through the CH340C. The SEN65's VDD needs the
always-on 3.3 V (P1-11); see `implementation-plan.md` section 3 for breakouts
that switch it.

## 3. Behaviour

### 3.1 Start-up

The first page is drawn at boot, without waiting for the sensor: placeholder `--` cells and the stamp `NO SAMPLE YET`. The SEN65's
first readings arrive about two minutes later (`sen6x` ignores the first
60 s). If none arrive within 180 s of boot, the header shows
`SENSOR MISSING`; it can show sooner if `sen6x` reports a failed read first
(4.4).

### 3.2 Header stamp

The header's right side shows when the newest SEN65 batch arrived, in local
time, upper case: `23 NOV 14:35`. It is the sample's time, not a clock, so
it also says how old the readings are. `-- --- --:--` means the batch arrived
before the clock was set (no Home Assistant or NTP sync yet). The time zone
is Home Assistant's (Settings > System > General), applied with each time
sync. Until Home Assistant first syncs, and with no Home Assistant at all,
it is the fallback set on the web page (section 3.4). A sensor error
(section 4.4) replaces the stamp, in red.

### 3.3 Backlight

The backlight is a `monochromatic` light on GPIO14 with `RESTORE_AND_OFF`:
its brightness is kept across reboots, but it starts off. Late in boot,
`on_boot` updates the display and switches the light on (keeping the restored
brightness) only if the lambda drew a page, so the panel's random power-on
contents are never seen. If no page can be drawn (the canvas is not 320x170:
wrong rotation or dimensions), the backlight stays off and the log says why,
once.
A backlight switched off from Home Assistant comes back on after a reboot,
once the first page is drawn.

### 3.4 Controls

| Control | Effect |
|---|---|
| Test Mixed / Test High buttons | The live readings in fixed state colours (4.2) for 60 s; a new press restarts the time |
| Backlight light | On, off and brightness, from Home Assistant or the web page |
| BOOT, short press (under 1 s) | Backlight 100% -> 50% -> 20% -> 100% (on, if it was off); any other level steps down |
| BOOT, hold 2 s | Test Mixed, once the 2 s are up |
| UTC Offset, Daylight Saving | Fallback time zone, used until Home Assistant first syncs its own; kept across reboots |

The fallback is a standard-time offset from UTC (hours, east positive, in
quarter hours) and a daylight-saving rule: none, US / Canada (second Sunday
of March to first Sunday of November, 02:00), Europe (last Sunday of March
to last Sunday of October, 01:00 UTC) or Australia south-east (first Sunday
of October to first Sunday of April). ESPHome cannot parse a time-zone name
on the device, so these are turned into rules there. Once Home Assistant has
sent a time zone that differs from the fallback, its time zone stays until
the next reboot, even if Home Assistant goes away; changes to the fallback
then wait for a reboot without Home Assistant. Home Assistant before 2026.3
sends no time zone, so with it the fallback stays in use and editable.

Test patterns recolour only cells holding a value; `--` and `----` keep their
real state, so a test page never shows a missing reading as a measurement.

- MIXED: PM2.5, PM10, PM1 high; VOC, NOx, HUM elevated; CO2, TEMP normal.
- HIGH: PM2.5, PM10, PM1, VOC high; NOx elevated; CO2, TEMP, HUM normal.

## 4. Values

### 4.1 Formatting

| Metric | Format | Notes |
|---|---|---|
| PM2.5, PM10, PM1 | `12.4` below 100, `124` from 100 up | tenths drawn small (5.2) |
| Temperature | `22.4`, always one decimal | °C, or °F if `fahrenheit: "true"`; no `-0.0` |
| Humidity | `46` | |
| VOC, NOx index | `125` | Sensirion index, 0-500 |
| CO2 | `612` | |

Rounding is `printf`'s, at the displayed precision. A value that does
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

### 4.3 Bands

| Classifier | Enter elevated | Enter high | Leave elevated (below) | Leave high (below) |
|---|---|---|---|---|
| PM2.5 (µg/m³) | 15 | 35 | 12 | 30 |
| VOC index | 150 | 400 | 130 | 350 |
| NOx index | 20 | 300 | 15 | 250 |

Each classifier is two `analog_threshold` binary sensors (elevated, high):
on at or above the upper threshold, off below the lower one, which gives
hysteresis so a reading near a boundary does not flicker. A band change
shows at once: esk1's 3-minute persistence existed to save e-paper refreshes
and is not used here. A stale reading leaves the binary sensors as they
were, and the cell shows FAULT meanwhile; the next valid reading carries on
from that state. These are project event levels, not official AQI
breakpoints or health limits.

### 4.4 Staleness and sensor errors

Each drawn reading has a `timeout: 180s` filter: with no update for 180 s
it becomes NaN, which shows as FAULT. Readings outside their range (VOC and
NOx 0-500, humidity 0-100, temperature -200..200, PM and CO2 below 0) are
FAULT too. The header shows:

- `SENSOR MISSING`: `sen6x` failed set-up (not on the bus), or nothing has
  arrived 180 s after boot;
- `SENSOR ERROR`: it reported before, now has no fresh reading and its reads
  fail.

While either shows, SEN65 cells without a usable reading are FAULT rather than
PLACEHOLDER. Warming up, or stale without read errors, is not an error.

## 5. Layout

Landscape 320x170, origin top left. Fonts are Terminus 4.49.1 BDF files at
their native sizes, 1 bit per pixel, through ESPHome's `font:`: ter-u14n
(8x14), ter-u16b (8x16 bold), ter-u28b (14x28 bold), and ter-u12n for the
`µg/m³` unit (30 px wide). All text is placed by baseline.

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

Header baseline y = 15. Title in ter-u16b from x = 4: the `title`
substitution, ASCII, at most 16 characters; a longer one is cut to 13 and
`...`. The stamp or sensor error is right-aligned at x = 316. The widest
pair, a 16-glyph title (128 px) and `SENSOR MISSING` (112 px), leaves 72 px
between them.

### 5.2 Cells

Each cell is 154x34. From the left:

- state bar, 6 px wide, full height (section 6 says when);
- label in ter-u14n at x + 8, baseline cell top + 22;
- value right-aligned at the value edge, baseline cell top + 25. PM and
  temperature draw their `.` and tenths in ter-u16b on the same baseline;
- unit starting on one edge per column, on the value's baseline. Left column: x + 116, where the 30 px PM sprite ends at
  x + 146; temperature's `°C` / `°F` (ter-u16b, 16 px) starts there too.
  Right column: x + 122, where `ppm` / `idx` (ter-u14n, 24 px) end at
  x + 146; humidity's `%` (ter-u16b, 8 px) starts there too. The PM unit is
  drawn only beside a value or `----`.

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

`color:` entries, written as 24-bit; the panel shows them as RGB565.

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

## 7. Updates

The display has `update_interval: never`; the `redraw` script draws the
whole page from the current states when something on it changes:

- a SEN65 reading arrives, or one times out (NaN);
- a test page starts or ends;
- the fallback time zone is applied, or Home Assistant's takes over (the
  header time can change).

A request draws 50 ms later, so one batch of readings lands in one page, and
never sooner than 1 s after the previous page; requests while one is pending
share it. A 30 s interval requests a redraw too, for changes no event
reports: the start-up wait running out (SENSOR MISSING) and `sen6x` failing
or recovering. So the page is drawn a few times a minute, never more than
once a second.

Each page sends the whole 108,800-byte frame (the driver's dirty box does not
compare pixels): about 22 ms of SPI at 40 MHz plus drawing. The panel has no
tearing-effect line; an unchanged area repaints with the same pixels, so
nothing is visible.

Between pages the CPU idles. `power_management` (ESP-IDF dynamic frequency
scaling) drops the clock to 80 MHz when idle and raises it to 240 MHz under
load; idle time is spent waiting for an interrupt, and Wi-Fi uses modem
sleep. Automatic light sleep is not used: ESPHome's backlight PWM runs from
the APB clock, which light sleep stops. 80 MHz is the floor because below it
the APB clock drops too, changing PWM, SPI and I2C timing.

## 8. Configuration

Substitutions in `cyd-air.base.yaml` (an entry point can override them):

| Substitution | Default | |
|---|---|---|
| `title` | `INDOOR AIR` | ASCII, up to 16 characters; no `"` or `\` |
| `fahrenheit` | `false` | `true` for °F |
| `display_rotation` | `90` | `270` turns the page the other way up |
| `utc_offset` | `-5` | first-boot fallback offset (3.4) |
| `daylight_saving` | `US / Canada` | first-boot fallback rule (3.4) |
| `font_dir` | `fonts/terminus` | a path, or a URL (Device Builder uses GitHub) |

Bands are the `analog_threshold` thresholds; the 180 s staleness is the
`timeout` filters; the test-page time is the `test_page` script's delay. The
display must keep `color_depth: 16`, a full buffer (the default with
`psram:`), `auto_clear_enabled: false` and its lambda; nothing checks these
at compile time.

## 9. Testing

On the panel. `cyd-air.panel-test.yaml` checks orientation, offset, colours,
the I2C bus and the repaint time first; a repaint over 50 ms makes ESPHome
log "took a long time" each time a page is drawn. Then the Test Mixed and Test High buttons show
every state colour with live readings, and unplugging the SEN65 shows
SENSOR ERROR once its readings time out and a read has failed: up to about
four minutes.

The renders made for the first implementation (a host-tested renderer, git
history before the switch to native components) show the same layout and
colours and remain the visual reference.
