---
name: create-feature
description: Add or change a feature in the esp32flight firmware within the limits of a small ESP32-S3 board. Use when the user wants a new feature, screen, app, setting, data source or alert on the device, asks whether something would fit or is possible on it, or wants to carry out a row marked "modify" in feature-tracker/FEATURES.md. Works out space, memory and time cost before any code, warns the user when it does not fit, and keeps the feature list up to date.
---

# Create or change a feature

The board is an ESP32-S3: two 240 MHz cores, an app slot of 2.5 MB, about 330 KB of internal RAM of which a
third is free, 8 MB of slower PSRAM, an 800x480 screen without a GPU. Decide whether a feature fits
**before** writing it, and say so plainly when it does not.

`T` stands for `python feature-tracker/tracker.py`. The tracker is local and gitignored; if it is missing,
estimate by hand from `idf.py size` and tell the user the list cannot be updated.

## 1. Understand and look around

- What should it show or do, where, how often does it change, does it need the internet, must it survive a
  restart? Ask only what changes the design.
- For a `modify` row, read its **Notes** in `feature-tracker/FEATURES.md` and its entry in `DETAILS.md`
  ("needed by" lists who else will feel the change).
- Search for something to reuse. This code already has: HTTPS with keep-alive (`http_util.c`), a worker for
  slow jobs (`tilemap_worker_submit()`), a background task for optional data (`extras_task`), map drawing and
  projection, popups (`ui_toast`, `ui_notice`), three text sizes, themes, a settings screen, and a file system.

## 2. Work out the cost: gate, before any code

Get the current state, then estimate from a similar feature in `FEATURES.md`, not from a feeling:

```sh
T budget                                  # needs a current build
T budget --app-kb 25 --ram-kb 4 --psram-kb 300 --assets-kb 200 --heap-free-kb N --psram-free-kb N
```

The last two are the real free memory of the running device, from `http://cadar.local/metrics`
(`..._min_free_bytes`, the lowest since start). Only the user can read that; ask for it when the feature takes
more than about 10 KB internal RAM or 200 KB PSRAM. Without it, call the RAM answer a guess.

Fill in this table and show it to the user for anything larger than a small tweak:

| | Need | Free | Left | How estimated |
|---|---|---|---|---|
| App slot | | | | |
| Internal RAM, fixed + while running | | | | |
| PSRAM | | | | |
| Assets partition | | | | |
| Time per update, and on which task | | | | |
| Network calls per hour | | | | |

Rules of thumb for the estimate, typical for this code:

| Thing | Cost |
|---|---|
| New screen with labels and a few widgets | 4-10 KB app |
| New data source: fetch, parse, show | 3-8 KB app |
| One more setting, device and web, 3 languages | 0.5-1 KB app |
| A text font at a new size | 20-60 KB app. Reuse `font_pl_14/16/20` |
| A Montserrat size nobody uses yet | 10-45 KB app; `grep` for it first, one label is enough to pull it in |
| Picture in the app, RGB565 + alpha | width x height x 3 bytes |
| Full-screen picture in memory | 750 KB PSRAM |
| HTTPS connection | about 40 KB while open, mostly PSRAM; several at once have exhausted memory here |
| Task stack | 3-10 KB internal RAM for good, or PSRAM if it never writes flash |
| New library | look in `FEATURES.md` under "Also frees": MQTT 13 KB, websocket 8 KB |

**Time.** Work out the order of growth with the real numbers: up to about 100 planes every 8 s, 40 list rows,
8250 airports, trail points of 15 minutes. Limits:

- In the LVGL task (event callbacks, timers, render functions, anything under `lvgl_port_lock`): under 10 ms,
  30 ms at the very most. No network, no files, no PNG decoding there.
- `flight_task` must finish inside its 8 s cycle and positions come first; put slow things after the render.
- Redraw only what changed (`label_set_if_changed()` and friends). Moving or blending large areas is the most
  expensive thing on this screen; a full redraw takes several frames.
- O(planes) per update is fine, O(planes²) is tolerable once per cycle but not per frame. Never scan a file or
  a table of thousands per plane without an index or a cache.
- PSRAM is slow for random access; hot inner loops work on a small internal buffer.
- `double` maths is done in software. Use `float` where metres do not matter.

**Verdict.** Say one of these clearly, with the number that decides it:

- **Fits**: go on.
- **Fits only if** something is removed, shrunk or moved to assets: name what, with sizes from `FEATURES.md`,
  and wait for the user's choice. If `CONFIG_COMPILER_OPTIMIZATION_DEBUG=y` is still in the build's `sdkconfig`,
  building for size (`CONFIG_COMPILER_OPTIMIZATION_SIZE=y` in `sdkconfig.board.crowpaneladv70`, then a fresh
  build directory) freed about 150 KB of app slot in a trial; it needs a test on the device.
- **Does not fit or cannot run well**: **stop, write no code, tell the user.** Name the limit it breaks, by how
  much, and offer the nearest version that works, for example: a phone or small server does the heavy part
  and the board only shows the result, a lower refresh rate, pictures from flash instead of memory, fewer items.

Typically impossible here: video or camera streams, running a language model or speech recognition, web pages
or PDFs on the screen, 3D, Bluetooth audio (the S3 has only BLE, and BLE next to Wi-Fi costs 50+ KB internal
RAM). Say so directly. A changed partition table is possible but needs one USB flash and the
user's agreement; keep `nvs` at `0x9000`.

## 3. Register it

```sh
T new my-feature --name "Short name" --what "What it does, one line" --tokens "setting_field label_name widget_name"
```

IDs are lower-case words with dashes. For a change to an existing feature skip this.

## 4. Build it small

- One module per feature, `main/<name>.c` with a small header, added to `SRCS`; it should come out again by
  deleting the file and a few call sites. Keep lines in shared files few and together.
- Large or temporary buffers: `heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT)`,
  check for NULL, and free them when the screen closes. No big local arrays: stacks are 3-10 KB.
- Constant data is `static const` (stays in flash). Large tables and pictures go to the assets partition, read by index.
- Widgets: create when the screen opens, delete when it closes. A hidden widget still uses memory.
- Slow work goes to `tilemap_worker_submit()` or the existing cycle; a new task needs a reason. One HTTPS
  request at a time.
- `ui_*` from other tasks only under `lvgl_port_lock()`; never `lv_refr_now()`; wrap sizes in `UISX()`/`UISY()`.
- Follow "Adding a setting" and "The app port" in `CLAUDE.md`. Only languages that still exist need texts.
- Free services get a cache and a pause between calls. FlightAware calls cost money: only behind
  `faflight_can_fetch()`, only for planes the user looks at.
- Put no keys, names, addresses or other personal details in source files; this repo is pushed. Settings hold them.
- If other features must work while it runs (alerts, positions), check that they still do.

## 5. Check and close the books

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File feature-tracker/build.ps1
T unclaimed                     # new lines
T claim my-feature              # takes all of them; give ranges if some belong elsewhere
T dead                          # nothing new may show up here
sh tools/host_tests.sh
T created my-feature --notes "limits, data source"
```

`created` measures the real size, writes it to `CREATED.md` and adds the row to `FEATURES.md`. For a `modify`
row use `T changed ID "what changed"`, which logs it and sets the row back to `keep`.

- Compare real size with the estimate. If it is more than twice as big, find out why (a font, a library,
  `sscanf`, a large static) before calling it done.
- If the app slot or RAM ends up below the reserve, tell the user even though it builds.
- Say what can only be tested on the device: smoothness, free memory after an hour (`/metrics`, "min_free"
  and "largest_block"), behaviour without Wi-Fi.
- Commit only when asked. `feature-tracker/` stays out of commits.
