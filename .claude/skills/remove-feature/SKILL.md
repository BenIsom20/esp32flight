---
name: remove-feature
description: Remove a feature from the esp32flight firmware cleanly. Use when the user asks to remove, delete, strip or drop a feature, setting, screen, layer or board, to process the rows marked "remove" in feature-tracker/FEATURES.md, or to free up space. Checks first what else depends on it, removes every trace, builds, proves nothing is left, and moves the row to REMOVED.md.
---

# Remove a feature

The owner of this fork is clearing space for features of their own. A removal is finished when the firmware
builds, nothing else lost behaviour, and no trace of the feature is left.

`feature-tracker/` is local and gitignored. Its `map/` says which feature owns each line of `main/`. If it is
missing, say so and stop: rebuilding it is a separate job, and removing without it means guessing.

Below, `T` stands for `python feature-tracker/tracker.py`.

## 1. Decide what goes

- The argument is a feature ID, a description, or nothing. For a description find the ID in
  `feature-tracker/FEATURES.md`. With nothing, list the rows marked `remove`, with their sizes, and ask which
  to start with unless there is only one.
- Read the row's **Notes**. They can limit the removal ("keep the setting", "only the web part"). If the notes
  ask for only part of it, that is a `modify`: use the create-feature skill.
- Never remove a row marked `core`. Rows marked `keep`, and anything that would break `flightaware` or
  `airspace`, need a clear yes from the user first; they use the owner's API keys.
- Features that lean on each other are best removed in one go: give all IDs to `plan`.

## 2. Check who depends on it

The build has to be current before and after, or the numbers mean nothing.

```sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File feature-tracker/build.ps1   # several minutes when cold
T refresh
T plan ID [ID..]
```

`git status` should be clean in `main/` first, so the removal is one reviewable diff. If it is not, ask.

Read the whole report:

1. **WOULD BREAK** lists code of other features that uses names of this one. For each, open the lines and
   decide: the use goes away with the feature (a check such as "no ship selected"), the shared piece must stay
   and change owner, or the other feature really needs it. "No purpose without it" lists children: a setting
   or screen that has no point any more.
2. **LEFT WITHOUT A USER** goes too, even though another feature owns it.
3. **SHARED LINES** are edited, never deleted whole. A helper shared by two features stays.
4. **OUTSIDE main/** is the app port, the simulator and the build files.
5. **LIBRARIES** and Kconfig options that only this feature used.

**Stop and ask the user when** a feature that is marked `keep`, `modify` or undecided would stop working or
visibly change, or a child feature would go with it. Say in plain words what they would lose and how much
space it is about. Uses that just disappear need no question.

The report finds names. It cannot see an order of calls, a side effect or a shared resource, so look for those
yourself in the lines being removed: a mount, an init, a mutex, a task start, a buffer someone else borrows,
a `static` that another path fills, a timer that also refreshes something else. Examples in this code:
`logos_init()` mounts the file system for everybody, and the web server starts mDNS, which the local receiver
needs.

## 3. Remove it

Work from the line lists in the report, file by file, bottom to top so the numbers stay valid. Delete whole
files with `git rm`. Then go through this list; skip what does not apply:

- [ ] **Code**: its functions, statics, prototypes, constants, comments, `#include`s
- [ ] **Poll call** in `flight_task.c`, its timer or background task, its buffers and their allocation
- [ ] **UI**: widgets and their render, hide and null handling in `ui.c`, `ui_map.c`
- [ ] **Setting**: field in `settings.h`; default, load and save in `settings.c`; control and save code in
      `ui_settings.c`. Close the gap in the settings tab: positions are hard-coded, so move the controls below up.
- [ ] **Labels**: in `lang.h` and in every language table in `lang.c`
- [ ] **Web** (`web_server.c`): form card, JS load and save lines, map or table code, help text, API docs;
      `config_get`, `backup_get`, `config_post`; its URI handler, and `max_uri_handlers` if many go
- [ ] **State JSON**: its fields in `publish_web_state()`
- [ ] **Alerts, MQTT entities, input actions** (`k_ui` in `input_ctl.c` and the action list)
- [ ] **Build**: `SRCS`, `REQUIRES`, `EMBED_TXTFILES` in `main/CMakeLists.txt`; `idf_component.yml`;
      `Kconfig.projbuild`; `sdkconfig.defaults` and `sdkconfig.board.crowpaneladv70`
- [ ] **Assets**: files in `assets/`, the `tools/` script that makes them, `apkflight/assets` links
- [ ] **App port**: matching code in `apkflight/platform/`, `apkflight/shim/`, `tools/simshot/`, the exclude lists.
      `apkflight/platform/settings_file.c` stores the raw `settings_t`: taking a field out of the middle shifts
      the rest, so bump `SETTINGS_VER` and drop the old-version prefix branches that no longer match.
- [ ] **Docs**: `README.md`, `docs/DATA-MODEL.md`, `CLAUDE.md`

Rules that bite:

- Deleting the listed lines is not enough where an `if / else if / else` chain or an initialiser is shared
  between features: join the rest by hand and read the result once.
- `parse_hhmm` must still start with `static int parse_hhmm` at column 0 (the host tests cut it out).
- Keep `nvs` at `0x9000`. Old NVS keys may stay on the device; they do no harm.
- Never edit `font_pl_*.c` by hand. A font, icon or glyph that lost its last user goes as a whole.
- Delete, do not comment out, and leave no `#if 0`, empty function or "removed" comment.
- Do not tidy code of other features on the way.
- `view_mask`, `VIEW_*` numbers and the screen names list hang together: removing a screen renumbers all three.

When every shared line is edited, take the feature off them: `T release ID`.

## 4. Prove it

Build again. A warning about an unused variable or function is a leftover: fix it. Then:

```sh
T leftovers ID                 # must end with "clean"
sh tools/host_tests.sh         # needs a host C compiler
```

`leftovers` checks that the feature owns no lines, its names appear nowhere, no code lost its last user, and
the linker discards nothing new; it also compares the freed space with the estimate. If far less was freed,
something still links it in: find that before going on. Hits in the docs need a look but do not block. If a name is a false hit (a
common word), check it, say so in the report, and archive with `--force`. Do not use `--force` for anything else.

For a change to screens, look at them: `tools/simshot` if its toolchain is available (see `CLAUDE.md`),
otherwise name the screens the user should check on the device. Do not claim it looks right without seeing it.

## 5. Close the books

```sh
T archive ID --notes "why, and anything worth knowing"
```

This writes the real freed size to `REMOVED.md`, drops the row from `FEATURES.md` and rebuilds the sizes. For a
partial removal, use `T changed ID "what changed"` instead.

Tell the user: space freed (measured) and free now, what else changed or went with it, what was not tested.
Commit only when asked, one commit per removal, without `feature-tracker/`. Flashing over Wi-Fi or USB is the
user's step, unless they ask.

If the build cannot be made to pass, put the code back (`git restore` on the files of this removal) and say what stood in the way.
