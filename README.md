<h1 align="center">esp32flight</h1>

<p align="center">
  A standalone desk flight radar on a single ESP32 board with a touchscreen,<br>
  also available as an Android app built from the same code.<br>
  Live aircraft around you: airline logos, routes, maps, alerts and a built-in web panel.<br>
  No Raspberry Pi, no server, no subscriptions, no API keys.
</p>

<p align="center">
  <a href="https://discord.gg/CwH8XKRnpz"><img src="https://img.shields.io/badge/Discord-join%20the%20esp32flight%20community-5865F2?style=for-the-badge&logo=discord&logoColor=white" alt="Join the esp32flight Discord"></a>
  <a href="https://ko-fi.com/theqkash"><img src="https://img.shields.io/badge/Ko--fi-support%20the%20project-ff5e5b?style=for-the-badge&logo=kofi&logoColor=white" alt="Support esp32flight on Ko-fi"></a>
</p>

<p align="center">
  <a href="https://theqkash.github.io/esp32flight/"><img src="https://img.shields.io/badge/flash-from%20your%20browser-4da3ff?style=flat-square" alt="browser flasher"></a>
  <a href="https://github.com/theqkash/esp32flight/releases"><img src="https://badgen.net/github/release/theqkash/esp32flight?color=2ea44f" alt="latest release"></a>
  <a href="https://github.com/theqkash/esp32flight/releases/latest"><img src="https://img.shields.io/badge/android-apk%20download-3ddc84?style=flat-square&logo=android&logoColor=white" alt="Android APK"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="MIT"></a>
  <a href="https://ko-fi.com/theqkash"><img src="https://img.shields.io/badge/ko--fi-support%20the%20project-ff5e5b?style=flat-square&logo=kofi&logoColor=white" alt="Ko-fi"></a>
</p>

---

> [!NOTE]
> **FlightAware users:** firmware before 0.4.7 could burn through AeroAPI credits very quickly (#37). 0.4.7 puts every FlightAware call under a monthly budget you set (900 by default, inside the free Personal credit), shows the calls and an estimated cost in the web panel and Home Assistant, and only looks up the flight you are watching. Update before you put a key back in.


<table>
<tr><td width="50%"><img src="docs/detail.png" alt="flight details" width="420"></td><td width="50%"><img src="docs/detail-forest.png" alt="forest theme" width="420"></td></tr>
<tr><td width="50%"><img src="docs/radar.png" alt="radar view" width="420"></td><td width="50%"><img src="docs/retro.png" alt="retro radar with rain" width="420"></td></tr>
<tr><td width="50%"><img src="docs/ambient-mode.png" alt="ambient mode with rain radar" width="420"></td><td width="50%"><img src="docs/route-map.png" alt="route map" width="420"></td></tr>
<tr><td width="50%"><img src="docs/photo.png" alt="aircraft photo" width="420"></td><td width="50%"><img src="docs/web-panel.png" alt="web panel" width="420"></td></tr>
</table>

## Quick start

1. Get one of the [ten supported boards](#hardware) - from the $15 Guition JC8048W550 to the original **Waveshare ESP32-S3-Touch-LCD-7** (about $35) - and a USB cable.
2. Open **[the browser installer](https://theqkash.github.io/esp32flight/)** in Chrome or Edge, click the button for your board, pick the serial port. The Waveshare 800x480 family and the Guition even share one auto-detecting binary.
3. Tap the gear icon, pick your 2.4 GHz Wi-Fi from the scan list, save. The device locates itself by IP (or type any city) and starts tracking.

Later updates install over the air from the web panel. The cable is only ever needed once.

No board at hand? The same radar also ships as an [Android app](#android-app).

## What it does

**On the screen**

- Live flight list within a configurable radius (1 to 250 NM): airline logo, type, altitude with trend arrow, speed, distance; the 40 nearest of up to 80 tracked
- Flight details: airline, route with cities, country flags and local airport times, progress bar, ETA and local arrival time, squawk, ADS-B category, aircraft photo (planespotters.net)
- Spotter line: which way to look (compass + elevation) and a flyover prediction ("passes you in ~3 min at 1.2 km")
- Five views: list + details, ambient auto-cycling mode, radar on a real map of your area with runway strips of nearby airports, weekly stats from Sunday (hourly chart, top airlines, daily records, METAR raw or decoded), retro CRT radar
- Optional extra objects on the radar: weather balloons from the SondeHub network and airspace outlines (CTR/TMA/danger, own free openAIP key); winds aloft at cruise level on the stats view
- Aviation or metric units (ft/kt or m and km/h), one switch
- Full-screen route map with the great-circle track, swipe pan and zoom, flight trails
- Map screensaver after idle: your observation circle, every aircraft in range, clock and weather; tap a plane for its route
- Aircraft class filter: pick any mix of airliners, light aircraft, helicopters, military and others; the class colors the type code in the list
- **Window view** filter: only the traffic you can actually see from a window, by compass sector and minimum height above the horizon (Earth curvature included)
- Full aircraft model names ("BOEING 737-800") for every aircraft from a bundled ICAO type table, whatever the data source sends
- Night mode, 8 color themes, 24 h or 12 h AM/PM clock, all settings on the touchscreen; auto-cycling can be turned off to follow one flight, or the details can stay on the nearest aircraft
- **Track a flight**: enter a callsign or registration (in the web panel or on the device) and the screen follows that one flight anywhere in the world, e.g. family on board, with a notice when it takes off and when it lands; stop it and your own sky is back
- Optional **altitude-colored trails** of the last ~15 minutes on the radar, the sky screensaver and the route map
- Radar and sky screensaver fill the whole screen with traffic, not just your radius; tap any plane or airport tag for a detail card at the bottom (both switchable)
- **Wake-up mode**: the screen stays dark until an aircraft comes within a radius you choose, then wakes on the radar with that plane selected
- Screensaver on a schedule or on demand (tap the clock), optionally without callsign labels; retro radar with your map under the sweep
- Pick which views the header button cycles through
- Optional route on the list and radar: origin/destination codes on list rows, cities in the tapped-aircraft bubble
- Optional backlight brightness control on boards that can dim (slider, off by default); OpenStreetMap map tiles with a built-in dark style

**Data**

- Free community ADS-B sources (adsb.lol, adsb.fi) merged live with automatic failover, refresh every 8 s; a source that refuses access is parked instead of asked every cycle
- Routes cross-checked against the aircraft's real position across three databases, so stale entries are rejected, not displayed
- Optional FlightAware key adds ticket-style flight numbers (FR4238) and live routes for the aircraft you are looking at, under a monthly call budget with usage and cost on display

**Alerts and integrations**

- Watchlist with gold highlighting; military and notable heavies (A380, AN-124, C-17...) always stand out
- Alert history on flash: emergency squawks, watchlist aircraft, incoming flyovers
- **Physical controls**: buttons and rotary encoders on a cheap PCF8574/MCP23017 I2C expander (or free GPIOs where a board has them) mapped to actions like view switching, radar zoom, altitude limits or brightness - configured in the web panel with a learn mode; custom decks can drive the same actions over HTTP (`/api/input`)

**Web panel** at `http://cadar.local`

- Tabs: Live (track-a-flight card, Leaflet map with trails and flags, flight table), History (spotting log with CSV export, alert history), Settings (full config with per-field help, FlightAware usage and cost), API (built-in reference)
- Follows your system light or dark mode, works on a phone
- OTA firmware updates from the browser, locked by default and armed from the device
- Prometheus `/metrics`, live `/screen.bmp` screenshots, optional password (HTTP Basic Auth) covering the panel and the whole API

## Android app

The same radar, compiled for Android from the same core sources, so every feature above ships on both at the same version. Download `esp32flight-vX.Y.Z.apk` from the [latest release](https://github.com/theqkash/esp32flight/releases/latest) and install it (sideload; Android 5.0 or newer, phones and tablets, arm64 + arm32).

- Always landscape, always fullscreen, notch and cutout areas included
- The canvas adapts to the screen: tablets render more list rows, a bigger radar and larger type instead of a stretched frame
- The web panel runs inside the app at `http://<phone-ip>:8080`
- Wi-Fi setup is not needed (the system connection is used) and settings apply live, no restart
- In the background the app stops all network traffic and picks up again when it is back on screen
- Source lives in [`apkflight/`](apkflight/), a thin SDL2 + shim layer over the shared code

## Setting up the integrations

All optional, configured in the web panel (Settings tab) or on the device (gear icon, Integrations tab). Empty field = feature off.

<details>
<summary><b>Family messages (the Isoms airline)</b></summary>

Messages to a private Telegram bot arrive as gold planes from Isoms International. Each shows on the same detail, map and radar screens as a real flight, with made-up figures. A message stays sealed until its flight lands 15 minutes later; the sender hears about the departure and when it was opened. Opened ones stay in the logbook, up to 100 flights.

1. In Telegram, send `/newbot` to [@BotFather](https://t.me/BotFather) and copy the token.
2. Enter it as **Telegram bot token** (device: gear icon, Integrations) and save. Never put it in a source file.
3. Everyone in the family writes to the bot once; it answers with their ID. List them under **Approved senders**: `123456789=Mom, 987654321=Dad`.
4. Optional: where the flights start, as `lat, lon` (empty: the Appleton, Wisconsin area).

Photos work the same way, with the words as their caption; an album becomes one flight per photo. Send them as photos, not as files. The device keeps 40 (4 MB in flash). When a new one needs room, the oldest opened one that is not a favorite goes with its message (an unopened one loses only its photo). Messages can be deleted on the message page (trash button) or in the web panel (History tab). Tap the heart on a photo to make it a favorite, up to 25, so that new photos always fit.

**Family photos on the idle screen** (device: gear icon, System; or the web panel) chooses what the idle screen does with the photos of opened flights: nothing (map only), photos only, photos left and map right, or in turns: 15 minutes of map, then every photo once. The photos move slowly, with caption, clock and weather on top. The photo modes use the sky map, not the retro radar.

**Timers** (the bell button): a focus flight flies one loop over home, inside the radar range, for as long as the study session lasts, and up to four countdowns fly in from far-away cities and land on home at the moment they count to. The bell page shows the countdowns as a departure board. They share one row in the plane list (tap it again for the next one), the idle screen shows the soonest, and a landing takes over the screen.

Stickers, videos and files are refused. Telegram keeps unread messages for 24 hours, so what is sent while the device is off for longer is lost. Only one device can use a bot. The flights are kept apart from real traffic (`isoms.c`, `ui_isoms.c`, `ui_slides.c`, `telegram.c`): they never reach lookups, statistics, logs or alerts.
</details>

<details>
<summary><b>FlightAware flight numbers and routes</b></summary>

> [!WARNING]
> **FlightAware bills every call, and a Personal account has no spending cap of its own.** Use firmware 0.4.7 or newer: older versions could exhaust the free credit within days (#37).

By default flights show radio callsigns (`RYR638T`). A FlightAware AeroAPI key adds the commercial flight number (`FR4238`) next to it and uses the live origin/destination as an extra route source. Create a **Personal** key at [flightaware.com/aeroapi](https://www.flightaware.com/commercial/aeroapi/) and paste it into **FlightAware API key**.

How 0.4.7 keeps the bill in check:

- Only the aircraft you are looking at (the selected one, or one of the three nearest airliners) is ever looked up, one call per minute at most, never while the screen is dark or the app is in the background.
- **FlightAware calls per month** (web panel, default 900) is a hard budget, persisted across restarts and spread evenly over the month. 900 calls stay inside the free Personal credit at the list price of about $0.005 per call.
- The panel shows the calls made this month and the estimated cost.
</details>

<details>
<summary><b>Watchlist</b></summary>

Comma-separated registration or callsign prefixes in **Watchlist**, e.g. `SP-LR,RCH,A388`. Matching aircraft are highlighted in gold and logged as alerts. Military aircraft and notable heavies are always highlighted, no entry needed.
</details>

## HTTP API

Everything the panel shows is plain HTTP on port 80. The full reference with examples lives in the panel itself, under the **API** tab. Summary:

| Endpoint | What it returns |
|---|---|
| `GET /api/state` | live JSON: flights with routes and trails, weather, network, stats |
| `GET /api/config` | current settings (passwords never included) |
| `POST /api/config` | update any subset of settings, saves and restarts |
| `GET /api/log` | spotting history TSV (epoch, hex, callsign, type, airline) |
| `GET /api/alerts` | alert history TSV (epoch, title, message) |
| `GET /screen.bmp` | live 800x480 screenshot of the display |
| `GET /api/messages` | Isoms logbook; `POST {"delete":no}` deletes one |
| `GET /metrics` | Prometheus metrics (aircraft, weekly records, heap) |
| `GET/POST /api/input` | run a named action (`?action=zoom_in`, `next_view`, `wake`, `screensaver`, `screen_off`, `screen_on`, `track_toggle`...) - for buttons, decks, automations |
| `GET/POST /api/track` | track one flight anywhere: `{"id":"LOT3AB","on":true}`, applied without a restart |
| `GET /api/input/last` | last physical input event, used by the panel's learn mode |
| `POST /ota` | firmware update (403 unless unlocked on the device) |

With a panel password set, every endpoint requires Basic Auth: `curl -u admin:PASSWORD ...`

## Data sources (free; the two marked layers take your own free key)

| What | Source |
|---|---|
| Aircraft positions (ADS-B) | [adsb.lol](https://adsb.lol) and [adsb.fi](https://adsb.fi) (personal, non-commercial use) merged |
| Routes + airlines | [adsbdb.com](https://www.adsbdb.com), [adsb.lol routeset](https://api.adsb.lol/docs), [hexdb.io](https://hexdb.io) |
| Map tiles | [OpenStreetMap](https://www.openstreetmap.org/copyright) standard tiles ((c) OpenStreetMap contributors); the dark style is applied on-device |
| Precipitation radar (optional overlay) | [RainViewer](https://www.rainviewer.com/api.html) |
| Geocoding, weather, timezones | [Open-Meteo](https://open-meteo.com) |
| METAR | [aviationweather.gov](https://aviationweather.gov) (NOAA) |
| Radiosondes | [SondeHub](https://sondehub.org) community network |
| Airspace outlines (optional, own free key) | [openAIP](https://www.openaip.net) |
| IP geolocation | [ip-api.com](https://ip-api.com) |
| Aircraft photos | [planespotters.net](https://www.planespotters.net) (photographer credited on screen), fallback airport-data.com via adsbdb |
| Airline logos | [sexym0nk3y/airline-logos](https://github.com/sexym0nk3y/airline-logos), [Jxck-S/airline-logos](https://github.com/Jxck-S/airline-logos), served on demand from [esp32flight-logos](https://github.com/theqkash/esp32flight-logos) |
| Country flags | [flagcdn.com](https://flagpedia.net) (bundled) |
| Airports + runways | [OurAirports](https://ourairports.com) (bundled, public domain) |
| Aircraft model names | ICAO DOC 8643 type designators (bundled table) |
| Offline world map | NASA Blue Marble |

Optional, with your own key: [FlightAware AeroAPI](https://www.flightaware.com/commercial/aeroapi/) for commercial flight numbers and live routes, billed per call by FlightAware and kept under the monthly budget described above.

## Hardware

Fourteen supported configurations, all running the same code. The Waveshare 800x480 family and the Guition share one auto-detecting binary; the rest are dedicated builds, every one of them a button on [the flasher](https://theqkash.github.io/esp32flight/) (the newest ports start on [the test-builds page](https://theqkash.github.io/esp32flight/beta.html) until the next release):

- **Waveshare ESP32-S3-Touch-LCD-7** (7", the original target, ~$35): ESP32-S3, 16 MB flash, 8 MB PSRAM, 800x480 RGB (ST7262), GT911 touch. Printable case: [on Printables](https://www.printables.com/model/1425850-waveshare-esp32-s3-7inch-capacitive-touch-display).
- **Waveshare ESP32-S3-Touch-LCD-4.3 / 4.3B / 5**: same pinout as the 7. Note: 4.3 units ship an 8 MB module (N8R8) - use the `-8mb` build (curated logo set, the rest fetched on demand from [esp32flight-logos](https://github.com/theqkash/esp32flight-logos)).
- **Waveshare ESP32-S3-Touch-LCD-7B** (7", 1024x600, ~$40): the sharpest panel, real brightness PWM via its helper MCU, large type on the detail view. Runs the memory buses at 120 MHz - the panel demands it. The Printables case for the 7 fits the 7B as well.
- **Waveshare ESP32-S3-Touch-LCD-7C / 7C BOX** (7", 800x480, ~$70): the boxed one - enclosure, battery, speakers, isolated IO. Audio hardware not used by the radar yet.
- **Guition JC8048W550** (5", ~$15): the budget pick, hardware-proven since 0.3.x.
- **Sunton ESP32-4827S043** (4.3", 480x272, ~$15): capacitive "C" and resistive "R" variants, each with its own build; the UI renders proportionally downscaled. Community-contributed.
- **Sunton ESP32-8048S070** (7", 800x480, ~$22) and its unbranded clones: colors and display window bench-tuned by the community.
- **Elecrow CrowPanel 5.0 / 7.0** (800x480, 4 MB flash class): single app slot, updates via the flasher (no OTA), logos on demand. Most unbranded 7" Amazon HMI boards are CrowPanel 7.0 rebrands - check the module marking (N4R8) if unsure. Hardware-confirmed by testers.
- **Elecrow CrowPanel Advance 7.0** (DIS02170A V1.2+, 7", 800x480, 16 MB): the newer Advance series with real backlight dimming via its helper MCU. V1.0/V1.1 hardware revisions are not covered.
- **BigTreeTech Panda Touch** (5", 800x480, ~$75): BTT's Bambu pendant is a regular ESP32-S3 display underneath. Flashing replaces the stock Bambu-remote firmware (restorable from a backup), and the battery makes it a portable radar.
- **M5Stack Tab5** (5", 1280x720, ~$60): ESP32-P4 with Wi-Fi over its ESP32-C6, battery, the crispest screen of the fleet. All three display generations (ILI9881C, ST7123, ST7121) are auto-detected.
- **Guition JC8012P4A1** (10.1", 800x1280, ESP32-P4, ~$40): the biggest screen of the fleet, Wi-Fi over its ESP32-C6, clean-room GSL3680 touch driver. Panel revision V1 hardware-confirmed; V2 (rear-case batch 2628+) has its own build awaiting a tester.
- **Elecrow CrowPanel Advanced 10.1 ESP32-P4** (10.1", 1024x600): Wi-Fi over its ESP32-C6, GT911 touch, real backlight dimming. Hardware-confirmed on board revision V1.2 by its first owner, who also contributed fixes; V1.1 uses the same wiring, V1.0 does not.

## Building from source

<details>
<summary>ESP-IDF 5.5+, ImageMagick and Node required</summary>

```sh
# one-time: fetch airline logos, airports, flags + generate fonts
./tools/fetch_logos.sh
./tools/fetch_airports.sh
./tools/fetch_flags.sh
./tools/gen_fonts.sh

idf.py set-target esp32s3
idf.py -p /dev/cu.usbmodemXXXX -b 230400 flash
```

Subsequent updates can go over the air from the web panel (`build/esp32flight.bin`).

The Android app builds from [`apkflight/`](apkflight/): `make` gives a desktop test build (SDL2 via Homebrew), `gradle assembleRelease` in `apkflight/android/` produces the APK. Native curl and mbedTLS are cross-compiled once with `apkflight/scripts/build_android_deps.sh`.
</details>

## Support the project

esp32flight is free, open source and has no subscriptions - but every supported board
in the table above had to land on my desk before its port could ship, and the next
ones are waiting. If this thing earned a spot on your shelf, a coffee genuinely
keeps new hardware coming:

<a href="https://ko-fi.com/theqkash"><img src="https://ko-fi.com/img/githubbutton_sm.svg" alt="Support on Ko-fi" height="36"></a>

Bug reports and feature ideas are just as welcome: [open an issue](https://github.com/theqkash/esp32flight/issues)
or drop by the [Discord server](https://discord.gg/CwH8XKRnpz) to chat, share spots and get help.

## License

MIT (c) [Łukasz Nowak (@theqkash)](https://github.com/theqkash)

Display bring-up adapted from Waveshare's demo code (CC0). Built with [LVGL](https://lvgl.io) 8 and ESP-IDF.
