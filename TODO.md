# To do later: ideas for Cady's device

Saved 2026-12-12. None of these are built or decided in detail. Sizes are guesses, not
measurements; about 453 KB was free in the app slot. Check space and memory with the
`create-feature` skill before building one.

## Memory concerns (device reading 2026-12-13, 19.3 h uptime, photo pan mode)

**These figures are from the physical board, not the emulator, and the board does not have
the latest code flashed.** So they are not a measurement of photo panning in the new code.
The emulator reports placeholder memory figures (64 MB free), so it cannot measure this.
Measure again on the board once it is flashed. The photo sizes below are worked out from
the code.

No crash seen: the last restart was a software restart. The lowest-ever figures match the
9.6 h reading, so nothing got worse between the two.

| | Now | Lowest since boot |
|---|---|---|
| Internal RAM free | 55 KB (largest block 25 KB) | 22 KB |
| PSRAM free | 982 KB of 6 MB | 104 KB |

- [ ] **Photos never appear on the board** (seen 2026-12-13, newly flashed, "photos left, map
  right"). The log shows every photo `FAILED, 640x480`, about every 30 s. Most likely too
  little PSRAM: it needs about 600 KB in one piece, and 560 to 770 KB was free in total (low
  point 76 KB). The emulator has 64 MB, so it works there. Still and fitted photos would need
  about 230 KB in split mode, but still 600 KB full screen.
- [ ] **Radar screen glitches a bit** on the board. Cause not looked into.
- [ ] **Check the new photo layout on the board** (changed in code 2026-12-13, not flashed yet):
  idle screen is map only or half photo, half map; photos are whole and still, about
  235 to 375 KB each, with a cut to black between them. "Photo flight time" on the web page can be 1
  minute for testing.
- [ ] **PSRAM low point of 104 KB**: a photo can need 1 MB, so this is the thin one. Cause not
  known. Note the figure after a restart with photos off, then with them on, and after
  opening the full-screen map.
- [ ] **Internal RAM** is not caused by panning (photos are kept in PSRAM). The 25 KB largest
  block is well above the 8 KB the flight task needs. Check again after adding any feature.
- [ ] Any feature below that holds a picture or a big list in memory has to fit in this.

## Main list

- [ ] **Birthday theme** (~5 KB)
  - Switches on by itself on her birthday, with a banner and confetti.
  - A special birthday flight from Isoms International.
  - Family can send messages ahead of time, sealed until that morning.
  - Keep her birthday date in settings, not in the code, so it stays off GitHub.
- [x] **Timer: study flight** (built 2026-12-16 with the countdown, 13 KB; logbook miles not done)
  - A 25 or 50 minute focus session shown as a flight from Orem. Landing means take a break.
  - Finished sessions add to her logbook miles.
- [ ] **Calendar** (~15-25 KB)
  - A short "departures board" list of upcoming events, with a countdown to the next one.
  - [ ] Ask first: does she already keep a calendar on her phone, and is it Google's? If so,
    look at reading it through its private link (repeating events add work).
- [ ] **Voice typing for calendar events**
  - Suggested: she uses her phone keyboard's mic and sends the event to the Telegram bot.
    The device replies with what it added, so she can catch mistakes.
  - Alternative: record on the device and use an online transcription service. Much more work,
    usually billed, needs another key.
- [x] **Buzzer when a message arrives** (built 2026-12-16)
  - Silent at night.
  - [ ] Test on the real board that the buzzer works. The speaker and mic may need the two
    small switches on the board set, and a speaker plugged in.
- [x] Random flight number instead of integer counting (built 2026-12-16)
- [ ] **Bug in the bot of sending sends to two different hubs instead of just cady's
- [ ] custom plane for each person
- [ ] get parents set up in telegram
- [ ] isom plane on the radar
## Other ideas

- [x] Countdown "boarding pass" to breaks and exams (built 2026-12-16, set on the device; not through the bot yet)
- [ ] Medical helicopter badge and colour (~2 KB); confirm Utah callsigns and tail numbers first
- [ ] Aircraft passport: a stamp for each new plane type seen (~8 KB)
- [ ] Quick replies: tap a heart or "love you" after opening a message (~3 KB)
- [ ] Frequent flyer card: who has sent the most messages and miles (~3 KB)
- [ ] Something personal: a favourite plane, an inside joke or a family place
