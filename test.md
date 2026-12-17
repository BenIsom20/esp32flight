# Final test before giving the radar to Cady

Work through this on the **real board, flashed with the final build**, not the emulator. Tick
each box as you go. If something fails, note what you did and the time; `/metrics` and the
serial log on COM4 help find it later.

Before you start:

- [X] Flash the final build. If you flash the assets partition too, it wipes stored messages
  and photos.
- [X] Turn off the emulator, or point it at a different bot (see `bot.todo.md`). Two programs
  using the same bot token both receive the same messages. That is very likely the "sends to
  two different hubs" bug in `TODO.md`.
- [X] Keep a browser tab open on `http://<board IP>/metrics` and write down a reading at the
  start, after each section and at the end.

---

## 1. Reading the overnight metrics (19.9 h run)

Overall it looks good. Nothing crashed, nothing is leaking, and the internal RAM figures match
earlier readings.

| Metric | Value | Verdict |
|---|---|---|
| `reset_reason 1` + `uptime 71692` | Power-on start, ~20 h up | Good: no crash or watchdog reset overnight. A crash would show 4 (panic) or 5-7 (watchdog). |
| `internal_heap_free 60 KB`, `largest_block 30 KB` | | Good. The flight task needs an 8 KB block and has plenty. |
| `internal_heap_min_free 23.7 KB` | Lowest point since boot | OK. It matches the 22.7 KB of earlier readings, so it is not getting worse. Treat anything under ~12 KB as a warning. |
| `psram_free 720 KB` of 6.1 MB | | Fine. The map tile and logo caches deliberately fill PSRAM down to about 0.8-1.2 MB and give it back when needed. |
| `psram_min_free 112 KB` | Lowest point since boot | **The one to watch.** Much better than the 8 B before the memory fixes, but lower than the PC model predicted (~470 KB). Something briefly took a lot, probably an aircraft photo (up to 1.5 MB) or the full-screen map. A slideshow photo needs one free block of about 375 KB. |
| `photo_buffers 1` | | Expected. The second (crossfade) buffer is taken only while 512 KB stays free. |
| `unique_aircraft 897` | | See section 7: this table only grows until the next restart. |

**Open question:** was a photo idle mode on overnight? The default is map only. If it was off,
this run says nothing about photos, and the soak test in section 7 has to be done with photos on.

---

## 2. The things you asked to check

### Countdown ("boarding pass")
- [-] Set a countdown on the device a few minutes ahead, with a reason. It appears as a flight
  in the list and on the radar, flying home. 
- [X] When it lands, it takes over the screen and the screen flashes. The flash stops when you
  touch the screen (or check how it is meant to stop).
- [X] Set one about 10 minutes out, **unplug the board for 2 minutes**, plug it back in. It is
  still there, at the right point on its route (it is saved in `trip.bin`).
- [X] Set one that lands **while the board is off**. When it starts again, the countdown shows
  as landed rather than vanishing or crashing.
- [X] Set a countdown weeks away (her next exam block) and check the days display reads well.
- [X] Stop a countdown, then set a new one. Only one countdown exists at a time.
- [X] Try a reason at the maximum length (64 characters), and one with an emoji: no garbled boxes.

### Study timer (focus flight)
- [X] Start 25 min and 50 min sessions. The flight leaves home towards its destination.
- [X] Landing ("take a break") flashes the screen, and the landed flight goes away by itself
  after about 10 minutes.
- [X] Stop a session halfway through.
- [X] Start a session, restart the board, check that it carries on.
- [X] A focus flight and a countdown at the same time, plus a message flight in the air:
  everything shows, nothing overlaps badly in the list.

### Message planes on the radar
- [X] Send a text message from an approved account. The bot answers "Isoms Flight N has
  departed. Lands in 15 min."
- [-] The gold Isoms plane appears **at the top of the list and on the radar**, moving from
  Isoms International towards Orem. Check it also shows on the screensaver map.
- [-] Tap it: sender, route, moving plane and countdown are shown, and **the text is not**.
- [X] It lands. The bot says "has landed and waits for Cady". Open it: the text shows, and
  the sender gets "Cady opened your message".
- [-] `/urgent hello` lands within about a minute.
- [X] Check the web panel, `/api/state`, the serial log and `/metrics` while a message is in
  the air: the text must not appear anywhere before landing.
- [X] The message plane does **not** appear in statistics, the spotting log, flyover alerts or
  the watchlist, and does not use up a FlightAware call (the call counter on the web panel
  stays the same).

### Remove the debugging timer
- [ ] **"Photo flight time (minutes)"** on the web panel (Display section) was set short for
  testing. Set it back to **15**, or take the field out so photos use the normal 15 minutes.
  Send a photo afterwards and check the bot says "Lands in 15 min".
- [X] If you mean a different on-screen debug countdown, remove it and check nothing else on
  the screen moves out of place.

### Filling the photo storage
Limits from the code: **40 photos, 4 MB in total, 400 KB each, at most 25 favourites**. Photos
are also refused once the file system is 85 % full. When room runs out, the oldest photo she
has already seen goes first, never a favourite. Its message stays in the logbook without the
photo.

- [ ] Send photos one by one until there are 40 (or until the 4 MB fills first). Every one
  lands, opens and joins the slideshow.
- [ ] Send number 41. The oldest seen, non-favourite photo goes. The new one arrives normally.
- [ ] Mark 25 favourites. The 26th heart is refused, and she can tell why. Send more photos: no
  favourite is ever removed.
- [X] After the storage is full, restart the board. All photos and hearts are still there,
  and the slideshow still runs.
- [ ] Check `/metrics` with a full store while the slideshow runs: `psram_min_free` should not
  fall much below the start-of-test value.

### An album that fills it all at once
Telegram albums hold **at most 10 photos**, so "filling it at once" means one album of 10 when
it is already nearly full, or 4 to 5 albums sent back to back.

- [X] With about 35 photos stored, send an album of 10. All 10 arrive as separate flights (each
  should carry the album's caption), each lands, and 5 older photos make room.
- [X] Send 4 albums of 10 within a minute (40 new photos), **none of them opened yet**. Expected
  from the code: they come in one at a time, one download per check, without waiting 45 s
  between them. Note how long it takes, and check the radar stays responsive meanwhile.
- [ ] **Send 45 photos that nobody has opened yet.** The code then has to remove a photo that is
  still sealed (the oldest one). Check what she would see: does the flight still land and open
  with its words and no photo, without an error? Decide whether that is acceptable.
- [X] Send a large photo (a 12 MP camera shot, sent as a photo, not a file). It arrives at
  800 px.
- [ ] Send the same shot **as a file**. The bot says it stayed at the gate.
- [ ] Pull the power **while an album is downloading**. After the restart there is no broken or
  half photo, and the rest of the album still arrives (Telegram keeps what was not confirmed).

---

## 3. Messages: unusual input

Same list as the bot tests in `bot.todo.md`, section 5. Each one must leave the board running,
with no restart (`reset_reason` and `uptime` on `/metrics` show it).

- [ ] Emoji only, a sticker, a voice note, a video, a GIF, a location, a contact, a poll: polite
  "stayed at the gate" answer, no flight.
- [ ] A 4096-character message (the Telegram maximum): stored, and the open view scrolls and
  shows all of it.
- [ ] Accented text (é, ñ, ü) and curly quotes: drawn correctly.
- [ ] Chinese, Arabic or Cyrillic text: stripped or refused. It must not show empty boxes, and
  must not create an empty flight.
- [X] 20 short messages in 10 seconds: all 20 arrive, in order, with no duplicates.
- [ ] `/start`, `/help`, `/anything`: the welcome text comes back.
- [X] Edit a message after sending it: the original stays (edits are ignored by design).
- [X] A message from an account that is not approved: one "private airline, your ID is ..."
  reply, nothing on the screen, and the web panel status shows who tried.
- [X] Add the bot to a group: it should be refused (BotFather setting) or ignored.

---

## 4. Set it up the way it will be at her place

She will be on a different Wi-Fi network in Orem. Rehearse the whole first start as if you
were her.

- [X] Change the Wi-Fi to a network the board has never seen (a phone hotspot works). Check that
  the touch screen alone is enough: the Wi-Fi scan and on-screen keyboard.
- [X] Wrong Wi-Fi password: a helpful hint is shown, and the board can be fixed without a PC.
- [X] Home location: **Orem**, with a sensible radius. Time zone shows Mountain Time, and it
  switches to and from daylight saving (check the time zone, not just today's offset).
- [X] Isoms International (lat, lon) is the family's home town. Message flights come from the
  right direction.
- [X] Clock 12 h, units in feet and knots or miles, temperature in °F, whichever she prefers.
- [X] Theme: Noorda. Check it at night too, with night mode on.
- [X] Night mode and the screensaver schedule fit a med student's sleep (screen dim or off at
  night, but a message landing at night is still waiting in the morning).
- [X] The FlightAware **monthly budget** is set to an amount you are happy to pay every month,
  for a year. Check the counter after a day of use.
- [ ] Set a **web panel password**. Without one, anyone on her Wi-Fi can download the settings
  backup, which contains the bot token and the Wi-Fi password.
- [ ] Write down how she reaches the web panel (IP address, or `cadar.local`, which did not
  resolve from Windows before).

---

## 5. Network and power trouble (it has to sort itself out)

- [X] Restart the router. Within a few minutes the board reconnects without being touched.
- [X] Unplug the router's internet (Wi-Fi up, no internet) for 30 minutes. The board keeps
  running, shows the last data or the plain radar, and recovers by itself.
- [ ] Wi-Fi off for 2+ hours, then on again.
- [ ] Pull the power 5 times in a row at random moments, including during boot and while a
  message is landing. It always comes back, with settings and the logbook intact.
- [ ] **Board off for more than 24 hours**, with a message sent meanwhile. Telegram only keeps
  undelivered messages for about a day, so it may be lost. The sender never gets a "departed"
  reply. Explain this to the family (see `bot.todo.md`).
- [ ] Plug it into a cheap phone charger instead of a good one. A brown-out shows as
  `reset_reason 9`.
- [ ] Wrong bot token, then the right one again: the status line explains it, nothing crashes.

---

## 6. Use it as she would

Hand it to someone who has never seen it, or use it yourself for a day without the PC.

- [ ] Every screen in the mode cycle: detail, route map, radar, stats. Tap planes, airports,
  the airport card and the aircraft photo.
- [ ] Open the full-screen map and an aircraft photo several times, then check `psram_min_free`.
  These are the most likely cause of the 112 KB low point.
- [ ] Settings she can reach by accident: brightness at minimum (can she still see enough to put
  it back?), switching off every view, filters that hide every plane. Each one must be easy to
  undo from the touch screen.
- [ ] The logbook: open old messages, scroll through a full logbook.
- [ ] The slideshow in each of its four idle modes, for at least an hour each.
- [ ] Any glitches left on the radar screen (noted in `TODO.md`, cause unknown).

---

## 7. Long run: leave it alone for 3-7 days

This is the test that matters most for a year without updates. Leave it running with the
**photo slideshow on**, messages arriving now and then, and the screen untouched otherwise.

Write down `/metrics` once or twice a day:

| Day | uptime | reset_reason | internal min_free | internal largest | psram free | psram min_free | photo_buffers |
|---|---|---|---|---|---|---|---|
| 1 | | | | | | | |
| 2 | | | | | | | |
| 3 | | | | | | | |
| 7 | | | | | | | |

Pass when:

- [ ] `uptime` keeps rising and `reset_reason` stays 1 (no unexpected restart).
- [ ] `internal_heap_min_free` stays above ~12 KB and `largest_block` above ~16 KB.
- [ ] `psram_min_free` stops falling after the first day, and stays above ~100 KB.
- [ ] The slideshow never shows a failed photo (the serial log on COM4 would show `FAILED`).
- [ ] The clock is still right on day 7.
- [ ] Planes, weather and airspace are still updating on day 7.

Known risk: `unique_aircraft` is kept in a table that doubles in size each time it fills (897
in the first day). After weeks of uptime that table can reach about 256 KB of PSRAM, and while
it is copied the old and new tables are both held. That is a plausible way for the PSRAM low
point to get worse over months. A weekly restart (see the ideas below) avoids it.

---

## 8. Ideas before wrapping it up

### Quality of life (small)
- **Weekly automatic restart** at about 4 am on a Sunday: resets memory fragmentation and the
  growing aircraft table, for a few hundred bytes of code. The best insurance for a year
  without updates.
- **"How to reach me" card** in settings: the IP address, the panel address, and a line such as
  "If something looks wrong, unplug me for 10 seconds."
- **Quick replies** after opening a message: a heart or "love you" goes back to the sender
  (already in `TODO.md`, ~3 KB).
- **Countdown from the bot**: `/countdown 2027-01-10 Boards` sent by family sets her boarding
  pass. Not built yet according to `TODO.md`.
- **More than one countdown** (exam, break, flight home), shown as a small departures board.
- **Logbook miles** for finished study sessions (planned, not built).
- **Birthday theme** (in `TODO.md`): turns on by itself on her birthday.
- **Brightness floor** so the screen can never be dimmed to unreadable.
- **Medical helicopter badge** for Utah's air ambulances (Life Flight). She would like it as a
  med student.

### Remove from settings: things she would never set
She will not add API keys or run Home Assistant, and every extra switch is one more way to break
something. Each removal also frees app space. Candidates from `feature-tracker/FEATURES.md`
(App KB in brackets):

| Remove | Why |
|---|---|
| `physical-buttons` (9.0) | Only for buttons or knobs wired to an expander chip, which she will not add |
| `mqtt`, `mqtt-screen` (4.4) | No Home Assistant |
| `push-ntfy` (0.9), `webhook` (0.8) | Telegram already covers family messages |
| `local-receiver` (2.2), `src-airplanes-live` (0.6) | She has no antenna |
| `carto-tiles` (0.8), `custom-tiles` (0.7) | Need a key or a server address |
| `web-api-docs` (2.5), `remote-actions` (1.3), `web-view-helper` (0.3) | Developer tools |
| `boards-other-s3` (0.9) | Only the CrowPanel Advance 7.0 is built |
| `filter-private-old` (0.1) | Already dead |
| Already marked remove: `satellites`, `retro-map`, `saver-retro`, `runway-lines` | Not done yet |

Keep the **FlightAware and openAIP key fields on the web panel** (behind the panel password),
but consider taking them **off the touch-screen Integrations tab**, so she cannot clear one by
accident. After the removals above, the Integrations tab on the device could hold only the
Family messages section, or go away entirely.

Use the `remove-feature` skill for each one, building after each.
