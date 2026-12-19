# Memory changes, 16 December 2026

The board was running out of PSRAM: `/metrics` showed `esp32flight_psram_min_free_bytes 8` and only
374 KB free 85 seconds after boot. Slideshow photos failed to decode because no block of memory was
big enough. This round of changes does three things:

1. **The PC app can now run with the board's memory**, so a fix can be checked before flashing.
2. **About 580 KB more PSRAM stays free**, mostly by dropping the big world map and by never
   loading a whole photo file into memory.
3. **Slideshow photos fade to black and back** instead of cutting, using one picture buffer that is
   reserved once.

## Results (PC app with the board's memory, 150 s, same settings and photos)

| | Before | After |
|---|---:|---:|
| PSRAM free while running | 355 to 510 KB | 890 to 950 KB |
| Lowest PSRAM free | 226 KB | 806 KB |
| Largest free block | 168 to 297 KB | 830 to 908 KB |
| Failed allocations | 0 | 0 |

The "before" figures match the board's own reading (374 KB free at 85 s), so the PC model is close.
Free PSRAM does not climb much higher than this by design: the map tile cache and the logo cache keep
filling until about 1.2 MB and 800 KB are left, and give memory back when something else needs it.

## How to run the PC app with the board's memory

Everything is already installed: WSL Ubuntu, clang, SDL2 and curl. Nothing to download.

Open a Windows terminal and enter WSL:

```sh
wsl -d Ubuntu-24.04
```

Copy the latest code into the WSL copy of the project, build the board version and start it:

```sh
rsync -a --exclude='/build-*' --exclude='/assets' --exclude='/apkflight/assets' \
  /mnt/c/Users/bmosi/CS537/cs537-docker/cs537-projects/esp32flight/ ~/esp32flight/
cd ~/esp32flight/apkflight
make -B board
./apkflight-board --size 800x480 2>&1 | tee /tmp/board.log
```

- `make board` builds `apkflight-board`, separate from the normal `apkflight`, which is unchanged.
  `-B` forces a rebuild: the WSL clock is an hour ahead of Windows, so `make` thinks the old program is
  newer than the code you just copied. `wsl --shutdown` from Windows resets the clock.
- To try a smaller board: `BOARD_PSRAM_KB=5000 ./apkflight-board --size 800x480`.
- To see only the memory lines, in a second WSL window: `grep board-heap /tmp/board.log`.

What it prints, all lines starting with `[board-heap]`:

- Every 10 s: PSRAM free, largest free block, lowest so far, failed allocations.
- **`new low`**: the first time free PSRAM drops under 1 MB, then each time it drops another 64 KB,
  with the 12 biggest holders, such as `375 KB  1 x  ui_slides.c:81`.
- **`FAILED`**: every allocation the board would have refused, its size and where it was made.

A holder shown as `malloc from 0x9c21a` is a plain `malloc`. To find the line:

```sh
addr2line -f -e apkflight-board 0x9c21a
```

The two `malloc from` holders of 750 KB each are the PC's screen buffers in `platform/sdl_port.c`.
They stand in for the board's two LCD framebuffers, which are the same size.

### What the PC model covers and what it does not

Covered:
- PSRAM size: 6,308,880 bytes, the board's `esp32flight_psram_total_bytes`. The 2 MB of program
  code the board copies into PSRAM is already left out of that figure.
- Which allocations go to PSRAM, following the firmware's settings: everything that asks for
  `MALLOC_CAP_SPIRAM`, and any plain `malloc` over 4 KB.
- Fragmentation: the arena allocates like ESP-IDF's heap, so a picture fails when no single block is
  big enough even if the total would be.
- 40 KB for each HTTPS request, which mbedTLS takes in PSRAM on the board.
- LVGL's image cache is off, as on the board.

Not covered:
- **Internal RAM.** Wi-Fi, the network stack and task stacks don't exist on the PC. Internal readings
  are fixed at the board's values, and a request too big for internal RAM (over 25 KB) fails as it
  would on the board.
- Speed. The PC decodes a photo in 8 ms; the board takes much longer, so timing-dependent overlaps
  can still differ.
- When the 40 KB TLS charge does not fit, the request is logged as failed but still runs on the PC.

## Changes in detail

### 1. Board-sized PSRAM for the PC app

| File | Change |
|---|---|
| `apkflight/platform/board_heap.c` (new) | The arena: a fixed 6 MB block with a segregated-fit allocator, the PSRAM/internal routing rules, tracking of who holds what, the reports and the TLS charge. The whole file is inside `#ifdef BOARD_HEAP`, so other builds compile it to nothing. |
| `apkflight/shim/esp_heap_caps.h` | With `BOARD_HEAP`, the `heap_caps_*` calls go to the arena and record the file and line of each request. Without it, nothing changes. `MALLOC_CAP_*` get their real ESP-IDF bit values. |
| `apkflight/shim/esp_system.h` | `esp_get_free_heap_size()` reports the arena with `BOARD_HEAP`. |
| `apkflight/platform/http_curl.c`, `http_client_curl.c` | Each request holds 40 KB of the arena while it runs (`BOARD_TLS_BEGIN/END`, empty without `BOARD_HEAP`). |
| `apkflight/lv_conf.h` | LVGL image cache 0 with `BOARD_HEAP`, as on the board (the normal app keeps 8). |
| `apkflight/Makefile` | New `board` target: `-DBOARD_HEAP -g` and `-Wl,--wrap=malloc,calloc,realloc,free`, so plain `malloc` from LVGL, lodepng and cJSON also lands in the arena. |
| `.gitignore` | Ignores `apkflight/apkflight-board`. |

The firmware is unaffected: none of this is compiled for the board.

### 2. The big world map is gone (625 KB of PSRAM, 236 KB of flash)

**Why:** `world.png` (800x400) was decoded at boot into 625 KB of PSRAM and kept until the
full-screen map was opened and closed, so usually forever. Decoding it also needed about 2 MB at once.
It was only used in one place: the **full-screen route map** (the Map button on a flight), and only
for the second or two before the sharp map tiles arrive, or with no internet.

The map next to the photos is drawn from downloaded tiles and never used `world.png`. Nothing changes
there.

| File | Change |
|---|---|
| `main/ui_map.c` | The full-screen map's placeholder is now the small world map (490x245), zoomed to cover the same area. Removed `ui_map_get_image()`, its buffer and its free on close. |
| `main/ui_map.h` | `ui_map_get_image()` removed. |
| `main/main.c`, `apkflight/platform/main.c`, `tools/simshot/sim_main.c` | Boot no longer decodes `world.png`. |
| `assets/map/world.png` | Moved to `backup/map/world.png`, so it is no longer put into the assets partition. |
| `main/ui.c` | Comment only. |

**What she will notice:** when she opens the full-screen map, the world shown for a moment before the
tiles appear is blurrier. The flight path and markers stay in the same places.

### 3. Photos are never whole in memory (up to 400 KB less per spike)

**Why:** a slideshow photo was read whole into PSRAM (up to 400 KB) before decoding. A photo from
Telegram was downloaded whole into a 400 KB buffer before being saved. Both spikes landed on a heap
that was already nearly full.

| File | Change |
|---|---|
| `main/jpeg_dec.c`, `.h` | The decoder reads straight from the open file a little at a time (512 bytes per request). `jpeg_size_file()` replaces `jpeg_size()`. `jpeg_decode_file()` replaces `jpeg_decode_scaled()` and writes into a buffer the caller supplies instead of allocating one. The decoder still scales as it decodes, one row of blocks at a time, as before. `jpeg_decode_rgb565()` for aircraft photos is unchanged. |
| `main/isoms.c`, `.h` | `isoms_photo_open()` / `isoms_photo_close()` replace `isoms_photo_read()`. While the file is open, no photo can be added or deleted, which is the same guarantee as before. `isoms_add()` takes the photo's length instead of a buffer and moves the downloaded file into place (`rename`) instead of writing a buffer. A download cut short by a power cut is deleted at boot. |
| `main/telegram.c` | The photo is downloaded with `http_get_stream()`, writing each 1 KB piece straight to `/assets/phnew.tmp`. The 400 KB size limit, the "try a smaller size" fallback and the check that the photo can be decoded all work as before; the check now reads the file. |

### 4. One picture buffer and a fade to black

**Why:** the slideshow allocated a new picture buffer for every photo. Later, with free memory in
pieces, no single 375 KB block was left, so photos failed. Now one buffer is reserved when the
slideshow starts, while big blocks still exist, and is never freed.

| File | Change |
|---|---|
| `main/ui_slides.c` | **Buffer:** `s_buf` is 400x480x2 = 375 KB, allocated in `ui_slides_start()` and shared by the slideshow and the photo next to an opened message. The view whose picture is in it owns it (`s_owner`). Before a decode, any picture showing the buffer is hidden, so a half-written picture is never drawn. The opened message goes first: while it is open, the slideshow waits, and if the message took the buffer, the slideshow moves to the next photo once it closes. If only photo messages are used (no slideshow), the buffer is taken the first time one is opened. |
| | **Fade:** the slideshow is now a small state machine: `SH_OFF`, `SH_SHOW` (10 s), `SH_FADE_OUT` (0.6 s), `SH_LOAD` (black while the next photo decodes), `SH_FADE_IN` (0.6 s). The photo, the dark strip, the words and the heart fade together. With only one photo, it stays on screen instead of fading out and back in. |
| | Removed: the per-photo allocation, the `PSRAM_SPARE` check and freeing the old picture first. |

How long the screen stays black is however long the board takes to decode the next photo, plus any
wait behind map-tile jobs in the shared worker queue. A crossfade with no black at all would need a
second 375 KB buffer. With the memory freed above, that should now fit, and it is the next step if
you want it.

### Also updated

- `feature-tracker/FEATURES.md`: the `family-photos` row mentions the fade and the 375 KB buffer.
- `feature-tracker/DETAILS.md`: `fullscreen-map` no longer lists `world.png`.

## Checked

- Firmware for the CrowPanel Advance 7.0 builds with no new warnings. App size: 2,156,560 bytes,
  0.5 KB more than before, with 454 KB still free in the app slot.
- `sh tools/host_tests.sh` passes.
- PC app with board memory: the slideshow decoded and showed photos 4–7 over and over with no failed
  allocations (figures above).

Not yet tested:
- **A new Telegram photo.** The streamed download was not exercised, because no photo was sent during
  the test. Send one to the bot and look for `flight N departed` in the log.
- **How the fade looks.** The test ran without a window. Run the commands above with a window, or
  look at the board.
- **Opening a photo message while the slideshow is showing.** This is the hand-over of the shared
  buffer.
- **The board itself:** after flashing, check `/metrics` again. `esp32flight_psram_min_free_bytes`
  should no longer be near 0.

## Flashing

To keep her messages and photos, flash only the app (`app-flash`), not the assets partition:

```sh
idf.py -B build-crowpaneladv70 -D SDKCONFIG_DEFAULTS='sdkconfig.defaults;sdkconfig.board.crowpaneladv70' \
  -D SDKCONFIG=build-crowpaneladv70/sdkconfig -p COM4 app-flash
```

`world.png` then stays in the board's flash, unused (236 KB). A full `flash` would remove it, but it
also rewrites the assets partition, which erases messages and photos.

# Crossfade with a second buffer, 16 December 2026 (later)

**Removed again on 19 December 2026.** On the board the second buffer was given back for want of
memory, so the slideshow has one 375 KB buffer again and fades through black. The
`esp32flight_photo_buffers` line in `/metrics` went with it. What follows is history.

The fade to black could stay black for a while, because the next photo was only decoded once the
screen was dark. Now, when memory allows, the slideshow holds **two** picture buffers. The next
photo is decoded into the second one while the current photo is still showing, and then they
crossfade over 1 second: the new photo comes up over the old one, and the words dip out and come
back with the new message. Nothing is black any more.

**Memory safety (`main/ui_slides.c`):**

- The second 375 KB buffer is taken only when at least 512 KB of PSRAM stays free after it, and the
  largest free block is big enough. If not, it asks again every minute.
- Free PSRAM is checked every second. If it drops below 192 KB, the buffer nobody is showing goes
  back, and the slideshow fades through black with one buffer until the idle screen is built again.
- With one buffer, everything works as before (fade to black).
- The next photo never pushes the photo on the screen out of its buffer. An opened photo message
  still goes first: it takes the spare buffer and leaves the slideshow photo alone.
- `/metrics` has a new line, `esp32flight_photo_buffers`: 2 = crossfade, 1 = fade to black.

**PC app with the board's memory (170 s):**

| | One buffer | Two buffers |
|---|---:|---:|
| PSRAM free while running | 890 to 950 KB | 586 to 642 KB |
| Lowest PSRAM free | 806 KB | 469 KB |
| Largest free block | 830 to 908 KB | 492 to 517 KB |
| Failed allocations | 0 | 0 |

The cost is about 310 KB of free PSRAM, not the full 375 KB, because the map-tile and logo caches
shrink to make room. With 1.1 MB less PSRAM (`BOARD_PSRAM_KB=5000`), the second buffer was declined
and the slideshow ran on one buffer with no failures. The give-back when PSRAM is low was not
triggered in any test.

Firmware: 2,172,080 bytes, 449 KB free in the app slot. Host tests pass.
