# Telegram bot: setup, rules and hardening

Everything you need to set up the Isoms airline bot, the settings that keep strangers and odd
messages out, and what is still worth adding to the firmware.

**What Telegram can and cannot enforce:** a Telegram bot has no "rules engine". BotFather (the
official bot that manages bots) only offers a few switches, such as "may it join groups" or the
command list. Every other rule (who is approved, which messages are accepted, size limits) is
enforced **by the board itself** in `main/telegram.c` and `main/isoms.c`. So this file has three
parts: BotFather settings (section 2), what the firmware already does (section 3), and what it
does not do yet (section 4).

---

## 1. How the bot works (in 30 seconds)

- A bot is a special Telegram account controlled by a program, here the board. It has a
  **token** (like `123456789:AAH...`), which works like its password.
- The board asks Telegram for new messages every 45 seconds (`getUpdates`). Nothing runs on a
  server, and you do not need one.
- Each family member opens a private chat with the bot and writes to it. The board stores the
  message, and the bot answers "Isoms Flight N has departed".
- Telegram keeps messages the board has not picked up for **about 24 hours**. If the board is off
  longer than that, they are lost.
- **Only one program may use a token at a time.** If the board and the emulator both use it,
  both receive the same messages. This is the "sends to two different hubs" bug in `TODO.md`.
  Give the emulator a second bot for testing (repeat step 2.1 with another name).

---

## 2. Setting it up in Telegram

### 2.1 Create the bot
1. Install Telegram on your phone or PC and sign in.
2. Search for **@BotFather**. Pick the one with the blue verified tick. Others are fakes.
3. Send `/newbot`.
4. Display name: for example `Isoms Airline`.
5. Username: must end in `bot` and be unique, for example `IsomsAirlineBot`. Something not easy
   to guess helps a little against strangers finding it.
6. BotFather replies with the **token**. Treat it like a password:
   - Paste it only into the board's web panel: **Device settings -> Family messages ->
     Telegram bot token**. It is saved in NVS on the board, never in the code.
   - Do not commit it, paste it into a chat or put it in a screenshot.
   - `apkflight/assets/settings.bin` from the emulator can contain it. Never commit that file.

### 2.2 BotFather settings (the "rules" Telegram itself offers)
Send `/mybots` to BotFather, pick the bot, then **Bot Settings**, or use the commands below.

| Setting | Command | Set to | Why |
|---|---|---|---|
| Allow groups | `/setjoingroups` | **Disable** | Nobody can add the bot to a group. The board ignores groups anyway, but this stops it at the door. |
| Group privacy | `/setprivacy` | Enable (default) | Only matters in groups. Leave it on. |
| Inline mode | `/setinline` | Off (default) | Not used. |
| Commands menu | `/setcommands` | see below | Gives the family a menu with only the two commands that do something. |
| Description | `/setdescription` | see below | Shown to someone who opens the bot before pressing Start. |
| About text | `/setabouttext` | `Family messages for Cady's flight radar.` | Shown on the bot's profile. |
| Profile picture | `/setuserpic` | The Isoms logo | Makes it look like the airline. |
| Webhook | none | **Never set one** | The board uses `getUpdates`. A webhook would stop it receiving anything. |
| Business / payments / web app / games | none | Leave off | Not used. |

Command list to paste after `/setcommands` (one per line):

```
start - How the Isoms airline works
```

Description to paste after `/setdescription`:

```
The Isoms airline flies your messages and photos to Cady's desk radar. Each one stays sealed until it lands, 15 minutes later. Only approved family members can fly. Send words or photos (with a caption if you like), not files, videos or stickers.
```

### 2.3 Approve each family member
The board only accepts people on its approved list, by their numeric Telegram ID.

1. The family member installs Telegram, finds the bot by its username and presses **Start**.
2. The bot answers: "This is a private airline. Your ID is 123456789." The web panel's
   **Status** line also shows "Not approved: Mom, ID 123456789".
3. On the web panel, add them to **Approved senders** as `ID=Name`, separated by commas:
   `123456789=Mom, 987654321=Dad, 555555555=Ben`. The name is what Cady sees (up to 23
   characters, emoji are dropped). The whole field holds 255 characters, which is about 10 people.
4. Save (the board restarts), then have them send `/start` again. They should get the welcome
   message.

### 2.4 Rules to tell the family
Put these in the family group chat or say them when you hand it over:

- Words and **photos** work. Files, videos, voice notes, stickers, GIFs and emoji-only messages
  "stay at the gate".
- Send photos as normal photos, **not "as a file"**. For a caption, type it in the photo's
  caption box. An album of up to 10 photos becomes 10 flights.
- Editing or deleting a message after sending does nothing: the first version has already flown.
- **No "has departed" reply within a few minutes means it did not arrive.** Send it again later.
  If the board was off for more than a day, earlier messages are gone.
- She gets the photo slideshow, but only the newest 40 photos stay (favorites are kept).
  When an opened photo makes room, its message goes with it. She can also delete messages.

### 2.5 If something goes wrong
- **Token leaked** (committed, screenshotted): BotFather `/revoke`, pick the bot, put the new
  token into the web panel. The old one stops working at once.
- **Status says "another program is using this bot"**: the emulator or a second board is running
  with the same token. Stop it.
- **Status says "Telegram does not accept the bot token"**: it was revoked or mistyped.
- **Someone should no longer send**: remove them from Approved senders. You cannot block
  someone from writing to a bot, but the board ignores them.

---

## 3. What the firmware already protects against

Read from `main/telegram.c` and `main/isoms.c` (December 2026):

| Case | What happens |
|---|---|
| Stranger writes | Not stored. One "private airline, your ID is ..." reply per person (the last 8 strangers are remembered), and shown on the web panel. |
| Groups or channels | Ignored completely. |
| Stickers, voice, video, files, location, polls, emoji only | Polite "stayed at the gate" reply, nothing stored. |
| Emoji and odd characters in text | Removed; curly quotes and dashes become plain ones. |
| Very long text | Telegram caps text at 4096 characters, and the board accepts up to 16 KB. |
| Too many messages in one check | Taken in batches of 5. A batch that does not fit the 96 KB buffer is retried one by one, and a single update that still does not fit is skipped instead of blocking everything. |
| Photo too big, or a progressive JPEG it cannot decode | Tries smaller sizes. A photo that never works gets "please send it once more" after 3 tries instead of blocking the queue. |
| Photo never fully in memory | Downloaded straight to flash in pieces. |
| Power cut during a download | Half-written file removed at boot. The message is confirmed to Telegram only after it is safely stored, so Telegram sends it again. |
| Photo storage full | Oldest opened non-favorite flight removed with its photo; an unopened one loses only its photo. At most 25 favorites. |
| Edited messages | Not requested (`allowed_updates` is only `message`), so ignored. |
| Token with odd characters | Rejected before it is put in a URL. |
| Message text before landing | Not shown on any screen, page or log. |

---

## 4. Rules still worth adding to the firmware

None of these are built. They matter mostly if an approved account gets carried away, or is
taken over. Each one is small and lives in `take_message()` in `main/telegram.c` or in
`isoms_add()` in `main/isoms.c`. Use the `create-feature` skill.

- [ ] **Cap on unopened flights.** The logbook holds 100 flights. Once all 100 are unopened,
  `make_room()` fails, the board stops confirming updates to Telegram, and **every later message
  waits in the queue**, then expires after 24 h. Suggested rule: at most ~30 flights in the air
  or waiting, and reply "The gate is full, Cady has lots to read. Try again later" instead of
  blocking the queue.
- [ ] **Per-sender rate limit.** For example at most 10 messages per sender per hour (albums
  count as one), with one polite reply when it is reached. This stops one person's 40-photo dump
  from pushing everyone else's photos out of the 40-photo store.
- [ ] **Don't remove sealed photos.** At present, more than 40 new photos before she opens any of
  them removes photos she has never seen. Rather refuse new photos ("Cady's photo hangar is
  full") while the oldest are still unopened.
- [ ] **Limit the welcome reply.** Every `/something` gets the full welcome text. Answer at most
  once per sender per hour, so a stuck client cannot make the board send replies all day.
- [ ] **Reject text that would show as nothing.** Check that Chinese, Arabic or Cyrillic text is
  refused like emoji (see `test.md` section 3), not stored as a blank message.
- [ ] **Shorter cap on text** (optional): 1000 characters may read better on the screen than
  4096. Reply with "That's a long one, please split it" when longer.
- [ ] **Stranger list:** only 8 are remembered, so a 9th stranger makes the first one get the
  reply again. Harmless; leave it unless it becomes noisy.

---

## 5. Abuse test list

Run these from an approved account and a second, unapproved one. After each, check that the
board did not restart (`reset_reason` and `uptime` on `/metrics`).

| Send | Expected |
|---|---|
| `/start` from a stranger | "Private airline, your ID is ..." once; second try gets no reply |
| `/start` from family | Welcome text |
| Emoji only | Stayed at the gate |
| Sticker, GIF, voice, video, file, location, contact, poll | Stayed at the gate |
| 4096-character text | Stored; reads fully once opened |
| Text in Chinese or Arabic | Refused or stripped, never a blank flight |
| 20 messages in 10 seconds | All 20 arrive once each, in order |
| Album of 10 photos with one caption | 10 flights, each with the caption |
| 4 albums of 10, back to back | All arrive; oldest seen photos make room |
| Photo sent as a file | Stayed at the gate |
| Bot added to a group | Refused by Telegram (after `/setjoingroups` Disable) |
| Same token in the emulator and the board at once | Both may show the same message (the "two hubs" bug). The status warns only if their checks overlap, so do not count on it. Stop the emulator. |
| Edit a sent message | Nothing changes on the board |
| Board unplugged, 3 messages sent, plugged in again within a day | All 3 arrive with their original departure times, some already landed |
