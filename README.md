# Portrait of Ruin for MiSTer (native ARM)

A work-in-progress port of *Castlevania: Portrait of Ruin* (USA) to the MiSTer DE10-Nano. The game's own ARM code runs
natively on the MiSTer's Cortex-A9 inside a host that stands in for the DS's hardware and system code (NitroSDK-PC),
and the Pinedra GPU core draws both screens. It runs at 60 fps. It is built the same way as
[Dawn of Sorrow for MiSTer](https://github.com/lucasborin9/dos-mister-port), and both can be installed side by side.

You need your own USA ROM dump (game code `ACBE`). No game data is included, and nothing extracted from the ROM is
ever committed.

**Status (2026-12-25, 0.9.1):** playable, but nobody has played it from start to finish on a MiSTer yet. Ten rooms and
bosses chosen for being heavy average 59.9–60 fps there. What's left for 1.0 is a full play-through and fixing what
players find.

## Installing and playing

1. Download `por-mister-port-<version>.zip` from the
   [releases](https://github.com/lucasborin9/por-mister-port/releases) and unzip it at the top of the MiSTer's SD
   card (`/media/fat`): it holds `por-native/` and `Scripts/por_setup.sh`. To build it yourself instead, see
   "Building" below.
2. Put your ROM in `/media/fat/por-native/` or `/media/fat/games/NDS/`, under any name.
3. In MiSTer's menu, open **Scripts** and run **por_setup**. It asks nothing. It:
   - finds your ROM, checks that it's the USA release (by its SHA-1), and copies it into `por-native` under the name
     the game uses;
   - puts **CV Portrait of Ruin** in the menu, under *Other*, and starts the launcher that plays it (now and at every
     boot).
4. Start **Other > CV Portrait of Ruin**. The first time, map the controller for it (A to R3). To use the right stick,
   also map **Stick 2** in the MiSTer main menu's *Define joystick buttons*: the core's own mapping screen doesn't
   ask for sticks. Load another core from the OSD to quit; your save is the `.sav` file next to the ROM.

On the first start the game says that the save data is corrupted and was deleted. That's its normal message when there
is no save yet. When a new game asks you to draw an emblem, press **START** to go on without one.

The display is chosen while playing (see Controls) and remembered. The few other settings are in `settings.txt`
(see Settings). Running **por_setup** again does no harm; `por_setup.sh --off` (over ssh) takes the game out of the
menu and the launcher out of the boot.

A game started from the menu leaves no files but your save. To report a problem, record a session: start the game with
`sh /media/fat/por-native/run_por.sh log` over ssh, or put `KEEP_LOGS=1` in `settings.txt` to record every session. Each
recorded session leaves its log, its buttons (`.inputs`) and the save as it was at the start (`.sav`) in
`por-native/logs/` (the last ten). Those three files let the run be replayed on a PC, so they make a complete bug report.

## Controls

The DS buttons are where you mapped them. The extra buttons a DS doesn't have control the screens:

| Button | Does |
| --- | --- |
| L3 | Shows or hides the small screen |
| R3 | Swaps which screen is big |
| R2 held | Shows the other screen in the big screen's place until you let go |
| L2 held | Touch: shows the touch screen big, the right stick moves a cursor and R2 touches |
| Right stick right / left | Next or previous border, then no border (integer 2×) |
| Right stick up / down | Full screen, or back to integer as it was, with its border |

Select, L and R belong to the game only. The last display style you chose is remembered for the next start
(`config/dos-border.txt`; delete it to go back to `settings.txt`, see Settings).

## What's new compared to the DS

- **Two screens on one:** picture-in-picture or stacked/side layouts, with screen swap and peek on buttons the DS
  doesn't have.
- **Display styles:** integer 2×, full screen, and integer with a border, switched in play with the right stick.
- **No touch screen needed for the main game:** START skips the emblem drawing of a new game, the one place that asked
  for the stylus. For drawing one, and for the Sisters mode, L2 and the right stick stand in for it.
- **Online and wireless menus** don't freeze: Nintendo WFC ends with "No access point in range" and co-op with
  "Wireless connection error", both back to the title.

## Fixes and improvements made along the way

- **Speed:** 60 fps in the heavy rooms. The sound is mixed on the second CPU core, and the game's sprite and
  3D-background drawing goes to the GPU's command list by a shorter path.
- **Voiced dialogue** went from 33 to 60 fps, without sound gaps: the game's streaming thread no longer uses up the CPU
  while a voice plays.
- **Nintendo WFC menus** used to wait at "Connecting" for good.
- **Buttons stuck from the start** (0.9.1): a button held while the game started could stay down for the whole run.
- **Thin lines between tiles** (0.9.1): one-pixel lines showed in the picture, most of all when it fills the screen on HDMI.
- **New rooms:** their textures are prepared faster, which should shorten the hitch at some doors (not yet measured on a
  MiSTer).
- Test modes that load any room, and a tour that measures the frame rate in ten of them (see Testing).

## Known issues

- The game hasn't been played through on a MiSTer yet. Only the start of a new game and the test rooms have been
  run there.
- Richter, the Sisters, Old Axe Armor and Boss Rush start and play in short PC tests only. The Sisters' touch attacks
  weren't tested with the right-stick cursor.
- The heaviest room found, the stairway in Master's Keep with the 3D castle behind it, can still drop a frame now and
  then (59.4 fps in its worst five seconds).
- Wireless and online play have nobody to connect to.

## Settings

Lines of `NAME=value` in `/media/fat/por-native/settings.txt` apply at every start; without the file, the defaults
below apply. For `run_por.sh` a value can also be set before the command, for example
`DOS_SCALE=border sh /media/fat/por-native/run_por.sh 1200`; it wins over the file. `DOS_SCALE` is only the first
start's display: after that, the one chosen with the right stick is used. The names start with `DOS_` because the
display code is shared with the Dawn of Sorrow port.

| Setting | Values |
| --- | --- |
| `DOS_SCREENS` | `pip` (default: the game's screen big, the other small in a corner), `stacked`, `side`, `top`, `bottom` |
| `DOS_PIP_CORNER` | the small screen's corner: `tr` (default), `tl`, `br`, `bl` |
| `DOS_PIP_MAIN` | which screen starts big: `bottom` (default) or `top` |
| `DOS_PIP_SIZE` | the small screen's width in percent (full screen only) |
| `DOS_SCALE` | `int` (default: 2×, every pixel the same size), `fill` (the whole picture, 2.5×), `border` (2× with the first border) |
| `DOS_BORDER` | a border PNG or a folder of them (default `borders/`) |
| `PND_240P=1` | 240 lines without interlace, for a 15 kHz CRT |
| `KEEP_LOGS=1` | every session started from the menu leaves its files in `logs/` (default: none) |

For "full screen" stretched to a 16:9 TV, use the core's OSD: Video → Aspect ratio → Full screen.

**Borders:** every PNG in `borders/` is a border, taken in name order (up to 8). Each is 640 × 480, with a
transparent window at x 64–575, y 48–431 where the game shows. Five come with the package: handheld-style frames in
black, blue, lime, red and white.

## Testing over ssh

`run_por.sh` loads the core itself and plays without the menu, for a set time:

| Command | What it does |
| --- | --- |
| `sh /media/fat/por-native/run_por.sh [seconds]` | Plays (default 180 seconds). |
| `run_por.sh log` | Starts the game as the menu does, with no time limit, and keeps this session's files in `logs/`. |
| `run_por.sh measure` | Plays by itself from a new game into the castle grounds (about 6 minutes) and measures where the time goes. Leave the controller alone; your save isn't touched. |
| `run_por.sh tour` | Plays ten heavy rooms and bosses for a minute each (about 12 minutes) and lists the frame rate of each. Start the game once first, so that there is a save; it uses a copy. |
| `run_por.sh replay por-<time> [from] [to]` | Plays one of your runs again (next to the script or in `logs/`) from its `.inputs` and `.sav`, up to frame `to` (default 15000), and measures from frame `from` on (default 6500). |

These runs write their log, and the frame times and buttons where they apply, as `por-<time>.*` next to the script.

## Building

In WSL with Docker: `bash scripts/docker/package_por_native.sh` builds `dist/por-native` and `dist/Scripts/por_setup.sh`
(it needs the NitroSDK-PC checkout with `patches/nitrosdk-pc-por.patch`, the ntrtwl NitroSDK headers and the Pinedra SDK,
see "Sources" and "Environment" in `CLAUDE.md`), and `bash tools/make_release.sh` zips them. To copy a build to the
MiSTer:
```
scp -r dist/por-native root@<mister-ip>:/media/fat/
scp dist/Scripts/por_setup.sh root@<mister-ip>:/media/fat/Scripts/
```

## Repository

- `docs/`: the plan (`native-port-plan.md`) and the working notes (`decomp-notes.md`).
- `port/`: our native code: the Pinedra 2D and 3D renderers (`gl2d`, `gl3d`), the MiSTer presenter, sound and input
  (`mister`), the host-side hooks (`nsp_mister`) and the game module (`por_module`).
- `patches/`: our patch to NitroSDK-PC.
- `mister/native/`: the setup script, the start scripts (`play.sh` from the menu, `run_por.sh` for tests) and the
  borders.
- `decomp/config/`: the dsd decompilation config (addresses and names only).
- `scripts/`, `tools/`: WSL/Docker build scripts, packaging, profiling and test tools.

## Credits

- NitroSDK-PC by Alex Drum; Pinedra GPU by catallo; ds-decomp (dsd) by AetiasHax.
- ntrtwl's NitroSDK and NitroSystem decompilations, used for headers and as the naming reference.
- DSVEdit by LagoLunatic, for the game's room data and memory locations.
- SDL 3.
- MiSTer native approach based on kimchiman52/3s-mister-arm and gibletto's Pinedra ports.

*Castlevania* and *Portrait of Ruin* are Konami's. This is an unofficial fan project, not connected with Konami or
Nintendo.
