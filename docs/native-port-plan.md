# Portrait of Ruin native port: plan

Written 2026-12-23, after the first session (mapping, naming, first boot). The details behind each figure are in
`docs/decomp-notes.md`. The DoS port this follows is `../DoS Mister Port/docs/native-port-plan.md`.

## Where it stands
| | |
|---|---|
| ROM map | 11,883 functions: main 3,851, ITCM 263, 119 overlays. Libraries from 0x0208A238 (1,330 functions) |
| SDK | NitroSDK 3.1 Release Plus 4 (DoS: 2.0). Also DWC 1.2, NitroWiFi 1.1, Ubiquitous CPS/SSL, Actimagine VX |
| Names | 747 library names in `decomp/config` (332 of them functions that game code calls), plus the 18 BIOS names dsd had. 109 of DoS's 118 patched functions found, and 4 more through their SDK 3 counterparts |
| PC (qemu) | title, file select, a new game (emblem by touch) and the first area at 60 fps under the emulated driver (M1, M2 without a save room yet) |
| Touch | not needed for the main game. The bonus Sisters mode needs it |
| Status (2026-12-24) | M1-M3 done: the user plays on the MiSTer (touch mode on L2; START skips the emblem). M4 on the PC: the opening movie is cheap (3.5 ms a frame under qemu), Nintendo WFC fails with error 50099 and local wireless with an error, back to the title. M6 on the PC: Richter, the Sisters, Old Axe Armor and Boss Rush start and play. Left: 60 fps in the slowest rooms (City of Haze 57.5), and the user's play-through (M5) |

**Go.** Every DoS-specific blocker so far had a direct PoR counterpart, fixed in the same places as in DoS: names, the
module's patches, one NitroSDK-PC change. No game code needed decompiling. The game runs its own code to the
title flow on the first day.

## What carried over from DoS unchanged
- The host and its MiSTer backend: `port/mister`, `port/nsp_mister`, `port/gl2d`, `port/gl3d`, and the
  NitroSDK-PC patch. Video, sound, input, timers, VRAM mirrors, the GPU frame thread.
- The module's design: the game's ARM code read from the ROM at start, library entries patched to the SDK layer,
  BIOS and CP15 stand-ins, the 3D-port redirection in loaded code, the DMA starters in ITCM (the same code, 0x38
  bytes higher).
- The tools: dsd, `libalign.py` (now with the library start configurable), `apply_libnames.py`, `gen_glue.py`, the
  build container and the qemu runs.
- DoS's names as patterns. 332 of PoR's functions match DoS's instruction for instruction, and 112 nearly, so naming took
  hours, not days.

## What is different
- **SDK 3.1, not 2.0.** NitroSDK-PC's upstream paths now apply (threads in a list, head/tail queues), and DoS's SDK
  2.0 branches mostly don't. But PoR's own SDK code is 3.1, not the 4.2 the layer follows, so in places it behaves
  like 2.0. Example: OS_CreateThread writing r0 and lr directly. Each patched function still has to be checked
  against 3.1 (DoS's R1 step), especially the structures the game and the layer share: OSThread past the context,
  alarms, FS archives, WMStatus (0x7C0 bytes).
- **Nintendo WFC.** DWC, NitroWiFi and the CPS/SSL stack sit in main (about 0x020BE000–0x020F61C0) and in ov001/ov003.
  The port is offline: the online menus must fail cleanly (no connection), as DoS's wireless stub does for local play.
  Not done yet.
- **Actimagine VX.** The logo means the game plays VX video, probably the opening movie. Decoding runs on the
  game's own ARM code. Its cost on the A9 has to be measured.
- **Size.** 119 overlays (DoS: 39), two playable characters on screen with a partner AI, 263 ITCM functions (DoS: 21).
  More rooms to measure for speed.
- **Touch.** No IPS needed. The Sisters mode needs a touch cursor (the right stick, which DoS's presenter uses for
  borders).

## Milestones
Each ends with a test that says it is done. "PC" means the armhf host under qemu in `por-mister-build`; "MiSTer"
means the user's DE10-Nano.

| # | Milestone | Done when |
|---|---|---|
| M1 | **Title and menus on the PC.** Name and check the rest of the library functions game code calls (366 of 490 named; the 31 unchecked first). Settle the alarm/tick choice and the C library | `swrun.sh` shows the title screen, the file select and a new game's first cutscene. No stub or unimplemented call in the log |
| M2 | **First room on the PC.** Start a game and walk in the first area with scripted presses | Frames of the first rooms match melonDS's for the same presses (screenshots compared side by side). Saving and loading through the host's backup file works |
| M3 | **On the MiSTer.** Package (`mister/native` renamed for PoR: ROM name, SHA-1, folder), the GPU path for 2D and 3D | The user plays from the title into the first area on HDMI. The log gives steady frame times (frame 0 left out) under 16.7 ms |
| M4 | **The VX movie and the network.** Measure the opening movie on the MiSTer. Make WFC fail cleanly | Movie plays at full speed (or the cost is known and has a fix planned). The online menus say there is no connection, without stopping |
| M5 | **The whole game.** The user plays through. Faults from their reports, as with DoS. Each heavy room measured | Dracula's castle and the paintings, the bosses (some 3D), partner switching and Dual Crushes, a full play-through on the user's save |
| M6 | **Bonus modes.** Richter, the Sisters (touch cursor on the right stick, behind a toggle), Old Axe Armor; boss rush | Each mode starts and plays |
| R | **Release.** DoS's R steps: the patched functions against SDK 3.1, the hardware model where PoR reaches it, scripted runs, the setup script | Same checklist as DoS's v1.0.0 |

**M1, the first milestone:** take the run to the title screen and through the file select. This session's last run
went past the ESRB notice, then reported its own new save as corrupt (`docs/decomp-notes.md`, "First session's last
run"). That fault comes first: the backup type and size against SDK 3.1, then the save's checksum. The 31 unchecked names that game code calls come
first, then the 124 still unnamed. CARD and the tick decide whether saves and timing work, so they go first among those.

## Effort estimate
DoS went from first naming to release in about five days of sessions (2026-12-19 to 12-23), with the host built from
scratch. PoR starts with the host done and the naming method proven.
- M1–M2: 1–2 sessions. The boot faults came about one an hour, and each had a clear cause.
- M3: 1 session, if PoR's rooms cost about what DoS's did. The presenter and GPU path carry over.
- M4: half a session for the network. The movie is unknown until measured.
- M5–M6: driven by play reports, as DoS's M7 was. Several sessions spread over the user's play-through.
- R: 1 session.

About **6–10 sessions** in all, with the most uncertainty in M5.

## Biggest risks
1. **SDK 3.1 against the layer's 4.2 structures.** Threads, alarms, FS and WM share structures between the game's
   code and the layer. A layout difference past the fields checked so far shows up as a hang or crash far from its
   cause, as fault 3 did. Check each shared structure against PoR's own code (R1-style) before relying on it.
2. **Speed on the MiSTer.** Two characters, more particle effects and 3D bosses. DoS's frame drops came from palette
   switching, and PoR may have its own hot spots. Each heavy room is measured, and nothing is optimized before a
   measurement shows the need.
3. **VX video decode** on the A9 at 800 MHz may not keep up. If it doesn't, the options are skipping the movie or a
   native decoder. Both are bigger jobs than anything so far.
4. **Unnamed and wrongly named library functions.** 450 of the 1,330 have no name, and three of libalign's names
   were already wrong (DLAddFront, CARDi_TryWaitAsync and an unchecked CARDi_ReadRom). A wrong name that is patched
   breaks things quietly. Names are checked against the instructions before a patch relies on them, as DoS learned
   in its M4.
5. **The WFC stack** initializing at boot or in menus in ways the host's network stubs don't expect.
6. **No reference recomp.** Correctness comes from comparing with melonDS by hand or by script, which is slower than
   DoS's frame-hash checks were.
