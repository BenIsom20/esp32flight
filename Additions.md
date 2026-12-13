# Additions: a gift for Cady

The radar stays as it is at heart. It gets personalised, loses a few things she won't use, and gains
family messages that fly to her on "The Isoms" airline.

## 1. Remove

Use the `remove-feature` skill, one row at a time, building after each.

| ID in `feature-tracker/FEATURES.md` | Why |
|---|---|
| `ships` | Orem is far from any sea |
| `lang-polish`, `lang-hungarian` | She only needs English |
| `lang-switch` | Pointless with one language |
| `update-check` | Advertises the original project's releases, which lack our changes |

Keep: `ota` (wireless updates, so a later version can be installed from a browser), both app slots,
and the features that use the openAIP and FlightAware keys.

## 2. Add

### A. Make it hers
- Change the name from Esp32 flight to a fun play on her name "Cady"
- Add a new colorscheme called "Norda" and make a colorscheme that resembles "Norda college of ostiopathic medicine" color schemes and things. 

### B. Messages through Telegram
- One bot. Each family member has a private chat with it.
- Only approved senders are accepted. Each has a display name ("Mom").
- The device checks for new messages every 30-60 seconds.
- A message is saved to flash before it is confirmed to Telegram, so a restart cannot lose it.
- The bot token and the approved senders are entered in the web panel and kept in NVS, never in source.
- Emoji are stripped, because the fonts cannot draw them.
- The bot API token is input via the ESP32 settings under integrations to enter it so that it never gets saved to git.

### C. The Isoms airline
Each message is a flight from **Isoms International** to Orem.

1. Someone sends a message. The bot replies: "Isoms Flight 12 has departed. Lands in 15 min."
2. A gold plane with an Isoms logo appears at the top of the list.
3. Cady taps it to see the sender, the route, the plane moving and a countdown. **The message is sealed.**
5. It lands, and she taps to open the message.
6. The sender is told: "Cady opened your message."

Rules:
- **Sealed until landing.** No screen, web page or log shows the text before then.
- The position is worked out from the departure time, so a flight carries on while the device is off.
- A message that arrives at night lands and waits to be opened.
- Past messages are kept in a logbook she can reread.

### Keeping fake flights out of the real features
Hold Isoms flights in their own list, not in the list of real aircraft, and hand them to the screens
that draw them. They must never reach:
- FlightAware lookups, which are billed
- route, airline and photo lookups
- statistics, the spotting log and MQTT
- emergency, flyover and watchlist alerts

Use the `create-feature` skill for steps 2-5, so that space and memory are checked before any code.

## 4. To check while designing

- **Memory:** each secure connection to Telegram takes memory, and several at once have caused
  trouble on this board. Messages must take turns with the other downloads.
- **Saving:** the background task for optional layers cannot write to flash, so saving messages needs
  to happen elsewhere.
- **Telegram:** confirm how long it holds unread messages (about 24 hours, not yet confirmed in its
  own documentation).

## 5. Still to decide do this after

| Question | Suggestion |
|---|---|
| Where on the map is Isoms International? | The family's home town |
| How long is a flight? | 15 minutes, and `/urgent` lands almost at once |
| Extras: special birthday plane, frequent flyer tally, quick replies from Cady | Later |
