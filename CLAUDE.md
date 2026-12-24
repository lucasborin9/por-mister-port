# Portrait of Ruin for MiSTer (native ARM): notes for Claude

This repo ports *Castlevania: Portrait of Ruin* to the MiSTer DE10-Nano the same way *Dawn of Sorrow* (DoS) was
ported in the sibling folder `../DoS Mister Port` (GitHub: lucasborin9/dos-mister-port, released as v1.0.0). The
game's own ARM code runs unchanged on the MiSTer's Cortex-A9, inside NitroSDK-PC's host, which stands in for the DS
hardware and system code. Pinedra's GPU core draws both screens. The target is 60 fps on HDMI and on a 15 kHz CRT.

Seeded on 2026-12-23 from DoS commit `e18b981`. Fixes can move between the two repos by hand.

## Rules
- **Bring your own ROM.** Never commit or publish the ROM or anything derived from it: extracted binaries or assets,
  generated code, savestates, frame recordings, or SDK and compiler binaries. `decomp/config` (addresses and names)
  is the only decomp output that is committed. The build reads the user's own files and checks SHA-1s.
- **Commit each step's work before starting the next**, without asking. Push only when the user asks, and each request
  covers only that push. Before every commit, check that git status shows no ROM-derived files.
- **Decompile only if really needed.** The game's code ships as it is in the ROM, and faults are fixed in the host,
  the SDK layer, the module's patches and the names.
- **Measure before betting:** estimate a change's ms/frame gain against the 16.7 ms frame before building it. Report
  steady frame times with frame 0 left out.
- **Fix issues as the user finds them in play**; no rounds of polish on their own. Their play reports and run logs are
  the queue.
- Look at anything before deleting or overwriting it.
- Keep reports concise.
- Don't fetch the Metrowerks compiler. Never set `PND_WAKE_KB`.
- Don't use or contribute to nitro-decomp/nitro: it forbids AI-written contributions.
- Keep the user's personal details (email, home network address, local paths) out of the repo and out of anything
  sent to outside services. Use `<mister-ip>` and `<project>` in committed files. The real values are in
  `CLAUDE.local.md` (git-ignored).

## Working with the user
- Claude writes the code; the user tests on the DE10-Nano.
- For a MiSTer test, give exact PowerShell `scp`/`ssh` commands. The user runs them from the project folder, so
  fetches take no destination (e.g. `scp "root@<mister-ip>:/media/fat/<folder>/<file>" .`). Never end a quoted
  Windows path with a backslash: `"...Port\"` makes a folder named `Port"`.
- Say how long a test run takes. Run logs are only needed when something goes wrong.

## Environment
- Windows 11. The Bash tool is msys2 bash with no python. Run Linux work in WSL (Ubuntu 26.04): write the script to
  the scratchpad first, then run `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- bash /mnt/c/.../script.sh`. Inline
  quoting through wsl.exe loses `$vars`.
- armhf builds run in the Docker container `por-mister-build` (Debian bullseye, clang-20, qemu-arm), made by
  `scripts/docker/setup_build_container.sh` (`POR_BUILD_CONTAINER`, `POR_SRC`, `POR_SHARED_SRC`, `POR_BUILD_IMAGE`).
  Mounts: project → `/port`, `~/por-mister/src` → `/src`, and `~/dos-mister/src` read-only at its own path, because
  `~/por-mister/src` holds its own NitroSDK-PC but only symlinks to the shared sources (ntrtwl, Pinedra, SDL3 and
  `armhf-prefix`, `pnd-emu`, pokediamond, `tools/dsd`). It was created from `por-mister-base`, a commit of the DoS
  container. The container stops when WSL restarts: run `docker start por-mister-build` before each use.
- **The ROM:** `~/por-mister/src/Roms/Castlevania - Portrait of Ruin (USA).nds`, game code ACBE, revision 0,
  67,108,864 bytes, SHA-1 `382602e3615b2282eead584014125e71b5b0f033`.
- Many copied scripts still say `dos-mister`, `dos_` or `DoS`. Rename them as each one is put to use.
- `gh` is not installed; Windows git pushes fine. For GitHub's API, use `C:/Windows/System32/curl.exe` (it uses the
  Windows certificate store; Git Bash's curl fails TLS here) with the token from `git credential fill`. Never print
  the token, and never use `-k`.
- Commits use the repo-local identity lucasborin9 with the GitHub noreply email.

## Sources (in WSL; PoR's in `~/por-mister/src`, DoS's in `~/dos-mister/src`)
- PoR's NitroSDK-PC checkout is `~/por-mister/src/nitrosdk-pc`: `2b9e51f` plus DoS's patch, applied on
  2026-12-23. PoR's own changes go there. `patches/nitrosdk-pc-por.patch` is its whole `git diff` (DoS's patch plus PoR's
  changes): regenerate it after each change with `git diff > patches/nitrosdk-pc-por.patch` there.
- **NitroSDK-PC:** `gitlab.melodicalbuild.com/pokemon/nitrosdk-pc`, MIT. DoS used commit `2b9e51f` plus
  `nitrosdk-pc-dos.patch` (now `patches/nitrosdk-pc-por.patch` with PoR's changes). That patch holds the host work (Pinedra hooks, sound, input, timers, VRAM mirrors)
  plus DoS-specific parts, such as rules for SDK versions older than 3 and the wireless stubs. Split those out as
  needed.
- **ntrtwl NitroSDK** (github.com/ntrtwl/NitroSDK, `1302d79`) and **NitroSystem** (`d636fb5`): public decompilations
  used for headers and as the naming reference. They aren't tied to any game.
- **Pinedra:** SDK 0.5.83 (`pinedra/sdk/pinedra-sdk-0.5.83`, with the standalone launcher kit), `catallo/pinedra-gpu`
  (LGPL/GPL), `pinedra-collection/collection`. SDL3 (zlib) is built by `scripts/docker/build_sdl3_armhf.sh`.
- **dsd** (ds-decomp v0.12.1, `tools/decomp/setup_decomp.sh`): maps the ROM's code. It names only 2 SDK functions on
  its own.
- **DSVEdit** (LagoLunatic) supports all three DS Castlevanias: room data, constants and memory locations.

## What's here (copied from DoS)
- `port/gl2d`, `port/gl3d`: Pinedra 2D and 3D renderers, including fog, the texture cache that keeps four versions
  of each texture, and depth-equal polygons.
- `port/mister`: the presenter. It has screen layouts, picture-in-picture (L3), swap (R3), peek (L2/R2 held),
  borders and display styles on the right stick, sound and input.
- `port/nsp_mister`: host-side hooks, frame logging and the wireless stub. DoS's ice-block and test-room code were
  left behind.
- `port/por_module`, `tools/por_module` (renamed from `dos_module`): the game module, made of BIOS stand-ins, boot code and the glue generated
  from `decomp/config` names. The game's code is read from the ROM at start, not built in.
- `tools/decomp`: library naming (`libnames.py`, `libalign.py`, `apply_libnames.py`; for PoR `dosmatch.py` and
  `name_por.sh`, which redo the names from the dsd-only config of commit 6826839).
- `tools/wsl`, `tools/nsp_mister`, `tools/gpuframe`, `scripts/docker`: the build, packaging, emulated-driver run
  (`emur.sh`; `swrun.sh`, the software renderer with screenshots), smoke test, frame comparison and replay tools.
- `tools/check`: `gate.sh TAG [BASE]` (is the output the same as another build's?), `soak.sh` (hangs), `timing.sh`; run them
  in WSL. The settings are in `port.env`.
- `mister/native`: setup script, start scripts and launcher entry. They still name DoS's ROM and SHA-1, and the
  borders are the user's five DS frames (black, blue, lime, red, white).

## How DoS was done, and what to expect here
- **Naming (DoS M1):** no named DoS decomp existed. 690 of its 999 system functions were named by matching against
  ntrtwl's code and following which functions call which. The port relies on 204 of them. For PoR, start by using
  DoS's named functions as patterns: code from the same SDK version is the same bytes in every game. The DoS
  `decomp/config` is in the sibling repo.
- **The first step:** map PoR with dsd, find its NitroSDK and NitroSystem versions, and measure how many of DoS's
  named functions turn up. Then get to the title screen on the PC under the emulated driver and estimate the rest.
- **The function swaps:** about 120 game functions were swapped for NitroSDK-PC's versions. DoS's bugs came mostly
  from NitroSDK-PC following a newer SDK than the game. Examples: a wireless status copy too large for the game's
  buffer, the alarm and timer timing, and the sound alarm lead (two periods for SDK < 3). Check each swapped function
  against the game's SDK version.
- **Emulated hardware:** VRAM had to appear at all its mirror addresses (DoS's Library bug). Palette and OAM aren't
  mirrored on the MiSTer side; the log says so if a game writes past them.
- **No recomp exists for PoR,** so a known-good reference has to come from an accurate emulator (melonDS): same save
  and button presses, then compare screens.
- **Speed:** each heavy room has to be measured on the MiSTer. DoS's frame drops came from palette switching that
  re-uploaded textures every frame.
- **Touch:** DoS needed LagoLunatic's IPS to drop its touch requirement. PoR is thought to need little or no touch.
  Check before planning a patch.
