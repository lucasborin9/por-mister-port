# Portrait of Ruin: decomp notes

Findings from mapping the ROM (USA, ACBE rev 0, SHA-1 `382602e3…f033`). The figures come from the user's own ROM. No
ROM data is kept here.

## Map (dsd 0.12.1, `tools/decomp/setup_decomp.sh`, 2026-12-23)
| | PoR | DoS |
|---|---|---|
| ARM9 binary | 1,008,064 bytes, uncompressed, at 0x02000000, entry 0x02000800 | 788,288 bytes, uncompressed |
| Module params (build_info) | 0x02000B5C | 0x02000B00 |
| BSS | 0x020F61C0 – 0x021CDF60 | 0x020C0740 – 0x0219E3E0 |
| ITCM / DTCM | 25,600 / 5,600 bytes (DTCM at 0x027C0000) | 25,536 / 128 bytes |
| Overlays | 119 (ov000–ov118), none compressed; ov000 at 0x021CDF60 | 39 |
| Functions | 11,883: main 3,851, ITCM 263, overlays 7,769 | 5,759 |

dsd warns only about calls inside ITCM that land on labels, which it makes external. `delink` and `lcf` pass.

## SDK versions
- **NitroSDK 3.1, Release Plus 4.** The header's SDK version is `0x03017534`, which decodes as major 3, minor 1, relstep
  30004 (relstep 300NN = release, patch NN). DoS is `0x02007532`: 2.0, Release Plus 2. pokediamond's crt0 gives 3.2.30001.
  ntrtwl's sources are 4.2.30001.
- **Version strings in main:** `[SDK+NINTENDO:DWC1.2.30003.060802.1930_DWC_1_2_PLUS3]`,
  `[SDK+NINTENDO:WiFi1.1.30000.0606161619]`, `[SDK+UBIQUITOUS:CPS]`, `[SDK+UBIQUITOUS:SSL]`, `[SDK+NINTENDO:BACKUP]`,
  `![SDK+Actimagine:VX]`. ov001 holds NitroWiFi strings, and ov003 holds the WFC/hotspot strings. **PoR links Nintendo
  WFC**: DWC 1.2, NitroWiFi 1.1, and the Ubiquitous CPS/SSL TCP/IP stack. It also links Actimagine's VX video codec
  (Mobiclip's predecessor). DoS has none of these. pokediamond links DWC 1.2 Plus 6 and WiFi 1.2, a close
  reference for the network libraries.
- **NitroSystem** writes no version string. Its version is judged from the code, against pokediamond's libnns, in the naming step.
- **What SDK 3 changes for the port:** NitroSDK 3.0 brought `SDK_THREAD_INFINITY`, with threads in a linked list and
  `OSThreadQueue` as head/tail pointers. NitroSDK-PC's SDK layer is written for that, the upstream path. DoS needed
  SDK 2.0 branches: in `os_context.c` (thread start) and `os_interrupt.c` (the IRQ thread queue as a bit mask), and
  `build_module.sh`'s forced `SDK_VERSION_MAJOR 2`. They don't apply to PoR: the module is built at the real version.
  DoS's 2.0-only patches don't apply either: the 6-argument backup requests, `WM_StartConnect` and the 0x7B8-byte
  `WM_ReadStatus`. Each is checked against 3.1 when it is used. CodeWarrior's 4-byte alignment of u64 still applies,
  because the compiler is the same.

## Naming (2026-12-23, `tools/decomp/name_por.sh`)
- **Where the libraries are.** `libsplit.py`'s first clean cut in main is at **0x0208A238**: 2,553 functions below it,
  1,298 above. NitroSystem's list and heap functions start right above it (NNS_FndInitList at 0x0208A444). This is
  libsplit's own result, and the DoS matches confirm it. The SDK block in ITCM starts at **0x01FFE0E0**: the DMA
  functions, as in DoS. The libraries are 1,330 functions, against DoS's 999. The DoS-named code ends at about
  0x020BE000. From there to the end of main (0x020F61C0) lies what DoS doesn't have: DWC, NitroWiFi, CPS/SSL and VX.
- **Against DoS's names (`dosmatch.py`)**, blanked instructions as `libalign.py` normalizes them. 537 of DoS's 679
  wanted functions are found: its 613 named library functions plus 66 functions its glue patches by address.
  | Evidence | Functions |
  |---|---|
  | exact: identical instructions, unique in both games (including the 18 BIOS stubs) | 292 |
  | exact by order: identical, several copies, only one between its neighbours' matches | 40 |
  | near: ≥95% / 90–95% / 85–90% similar, in the window between matches | 41 / 45 / 26 |
  | through calls: the k-th callee of a matched pair | 93 |
  504 pass the callee check. The 33 that don't, and the near matches below 90%, aren't taken as fixed.
- **Against pokediamond (NitroSDK 3.2) in link order (`libalign.py`)**, with those 504 checked matches and
  `libnames_manual_por.txt` fixed (DC_FlushRange). **880 of the 1,330 library functions are named, 762 of them
  checked.** Of the 490 library functions that game code references, 366 are named, 335 checked. The 744 checked names
  that replace `func_` names went into `decomp/config`. dsd's `delink` and `lcf` still pass. pokediamond's SDK
  is much closer to PoR's than DoS's is: it named most of the WM and CARD code that changed after 2.0.
- **DoS's glue list:** the 118 game functions the DoS module patches.
  - **109 are found in PoR** under the same name, or at the matched address for the 6 that DoS patches by address
    (CARD_WaitBackupAsync's task, the 4 DMA starters in ITCM: 0x01FFE25C→0x01FFE294, 0x01FFE2BC→0x01FFE2F4,
    0x01FFE2F4→0x01FFE32C, 0x01FFE368→0x01FFE3A0).
  - **4 have SDK 3 replacements, all found:**
    - WM_StartConnect is a macro for WM_StartConnectEx (0x020A8778).
    - The two 2.0 backup requests became CARDi_RequestStreamCommand (0x020A654C).
    - DoS's unnamed 0x0206B628 is CTRDG_Init (0x020B019C).
  - **5 are left to check in M1**, all in CARD:
    - CARD_LockBackup and CARD_UnlockBackup: not found.
    - CARD_IsAvailable and CARD_WaitBackupAsync: DoS's match (86–87%) and pokediamond's names (CARDi_TryWaitAsync,
      CARDi_WaitAsync) disagree at 0x020A5D98 and 0x020A5DB4. In SDK 3, CARD_WaitBackupAsync wraps CARDi_WaitAsync.
    - CARDi_ReadRom: named but unchecked, at 0x020A68D8.
  - All 4 veneered functions are found: OS_EnableIrqMask, OS_IrqDummy, OS_SetIrqFunction and OS_WakeupThread.
    The 3 veneered variables (OS_IRQTable, OSi_IrqThreadQueue, OSi_ThreadInfo) are found from the functions that use
    them when the module is built.

## First boot on the PC (2026-12-23; host and module under qemu-arm in `por-mister-build`)
The module is `port/por_module` (DoS's, with PoR's crt0 addresses: module params 0x02000B5C, C runtime init 0x020BE288,
NitroStartUp 0x02000B58, static initializers 0x020BE3EC, NitroMain 0x02000C3C, room for 128 overlays). It is built at
SDK 3.1 and has 131 patches, 6 veneers and 3 stubs, the same three as DoS's. The faults, in order:
1. **SIGILL at 0x0209CEA8:** SDK 3's OS_InitArenaEx sets CP15 protection region 2 and the data permissions, which DoS
   never did. Named OS_SetProtectionRegion2, OS_SetDPermissionsForProtectionRegion and OS_GetDTCMAddress (0x0209CE58,
   which libalign had as DLAddFront). The layer's no-op setters, or `por_nothing`, take them.
2. **Hang with black screens, no overlay loaded:** the FS waited for card reads. CARDi_ReadRom (0x020A68D8) was named
   but not checked, so the game's own card DMA ran. Named by hand and patched to the layer, as in DoS.
3. **Segfault at 0xAD0 in FS_InitFile:** a thread started with a NULL argument. The game's own SDK 3.1
   OS_CreateThread writes the argument and the return address into the context's r0 and lr, as 2.0 did. The layer
   took them from there only for SDK < 3. Now it takes them whenever OSi_SetContextCall didn't set them
   (`sdk/nitro/os/os_context.c`).
4. **Black screens, main thread asleep in CARDi_LockResource:** SDK 3 inlines CARD_LockBackup into the game's
   CARDi_LockResource, while CARD_UnlockBackup went to the layer's no-op. The game's lock was never released, so
   the next save waited forever. The game's CARDi_LockResource and CARDi_UnlockResource are no-ops now, like the layer's.

Also found: PoR's WMStatus is 0x7C0 bytes (DoS: 0x7B8). CARD_IsAvailable is at 0x020A5D98, where libalign had
CARDi_TryWaitAsync. The backup wait is 0x020A5DB4, patched to the layer's CARD_WaitBackupAsync as in DoS. The patched set
otherwise follows DoS's. The tick, OS_IsAlarmAvailable and five C library functions stay the game's own code
(`keep_native.txt`).

**Result:** the game creates its save, then shows "Licensed by Nintendo", the Konami and Actimagine logos and the
ESRB online notice, loading overlays 0, 1, 5–9, 25–28 and 39 on the way. The emulated-driver run (`emur.sh`) holds
60 fps under qemu at about 5 ms of CPU a frame. Its screenshots come out black, because the host's screenshot hook
reads the software frame, which the GPU path doesn't fill. Pictures come from `swrun.sh`, the software renderer.

## Touch (2026-12-23)
- **What reads the touch panel:** the game calls the SDK's TP functions in two places.
  - `func_02012524` in main samples it each frame (TP_RequestSamplingAsync, TP_WaitRawResult,
    TP_GetCalibratedPoint) into the game state: the structure at `*0x020CA580`, offset 0x6244 (pressed flags, then
    the point).
  - ov003, the Nintendo WFC setup screens (online only), uses auto-sampling.
- **What reads that state:** 21 functions use offsets 0x6244–0x625F: 14 in main, 4 in ov000 (the gameplay overlay,
  loaded at start), 2 in ov025 and 1 in ov036. One helper in main (0x0205AC30) is called from ov025 (6), ov026 (5)
  and ov036 (3), and one (0x02033830) 57 times from main. This is a count of uses, not proof that touch is optional.
  The overlays aren't identified yet (DSVEdit's PoR constants map them).
- **What is documented:** the main game doesn't need the stylus (RPGFan, GameSpot; Igarashi said touch use was
  "toned down considerably"). Touch is optional: directing the summoned partner to a point, and the map and menus,
  which buttons also work. **The bonus Sisters mode (Stella and Loretta) attacks by touching enemies, so it needs touch.**
- **For the port:** no IPS like DoS's is needed for the main game. The host can touch: `NITROSDK_PC_AUTOPRESS` TOUCH@X/Y in
  tests, and a right-stick cursor. DoS's presenter took the right stick for borders and display styles, because DoS was
  patched not to need touch. The Sisters mode needs that cursor back on the MiSTer, behind a toggle (a later
  milestone, optional). The first play-through checks that
  nothing in the main game waits for a touch.

### First session's last run (`swrun.sh`, 2,332 frames)
After the ESRB notice the game says **"Save data is corrupted. Data has been deleted."** about the save it wrote at
start in the same run. Then, after the A press, it slows to a crawl while its background worker thread
(0x02061C9C, which polls a job list) runs. This is the open fault, and M1 starts here. What is known:
- The game's own backup calls (0x02011998 read, 0x020118F4 write) pass the request numbers the layer expects: 6
  READ_BACKUP in receive mode; 8 PROGRAM_BACKUP with verify, 10 retries. The argument order (offset and memory) is right.
- The writes reach the host's file: 64 KiB, data in every 256-byte block.
- Not checked yet: the chip size the layer derives from the game's CARD_IdentifyBackup type (SDK 3.1's encoding
  against 4.2's), and the game's integrity check (GetCRC16 goes to the layer's SVC_GetCRC16).

## M1 (2026-12-23): to the title, file select and name entry
- **"Save data is corrupted" is the game's normal first boot.** The backup type is 0x1001 (512 Kbit EEPROM, 64 KiB),
  and the layer gives that size. With no save the game reads the system block at 0xE000, finds it blank, says the data
  is corrupt, formats the whole chip in 0x80-byte writes and writes a new header (0x2DC bytes at 0) and system block.
  Booted again from that save it only reads, and says nothing. The card.c log behind `POR_BACKUP_LOG`
  (`MODULE_CFLAGS=-DPOR_BACKUP_LOG tools/wsl/build_module.sh`) shows each request.
- **The stall after the logos:** the game's streaming thread (0x020614F0, a 32-entry job list of 0x5C bytes) budgets
  its card reads by VCOUNT: it reads while the line is before 182 and spins through vblank until the next frame. Game
  code that spins without calling the layer never let the host move the display on, so VCOUNT stayed at 192 and the
  thread spun forever. NitroSDK-PC stops such code on x86 only (`host/preempt.c`). It now does on ARM too: the game's
  code is whatever runs from DS memory (0x01FF8000–0x03000000, so ITCM, main RAM with its mirrors, and DTCM), the
  module's never. The trampoline keeps r0–r12, lr and the flags (the game never uses VFP), and returns to ARM or Thumb
  code. DoS never hit this, as it had no such wait.
- 0x0208A444 is a list's GetNext (`(list, obj)`, returns the next object), not NNS_FndInitList, as libalign had it.
  Not patched, so harmless. To fix with the other unchecked names.
- **Tests:** `swrun.sh` with `NITROSDK_PC_DRAW_SHOTS_ONLY=1` draws only the frames around each screenshot, so a run goes
  at the game's speed between them: 3,600 frames in about 13 minutes. The emulated-driver run holds 60 fps with
  about 10 ms of CPU a frame on the title (under qemu, on the PC).
- Run t2 (from the formatted save, START at 1800 and then A): the logos, the castle intro, the title (RANKING / GAME
  START / SHOP MODE), the attract intro, file select (SELECT DATA, NEW GAME on file 1) and the name entry keyboard.

## M2 and M3 (2026-12-23)
- **The fixed clock's give-up:** on the fixed clock (the tests and the MiSTer's play.sh) a stop needs the spinning
  code found twice in the same state, else 500 signals, 2 s. The streaming thread's wait never repeats exactly, so each
  wait took 2 s: 3,600 frames took 13 minutes in `swrun.sh`. On ARM the give-up is now 2 signals (about 5 ms,
  `NITROSDK_PC_SPIN_GIVE_UP`). 9,000 frames now take 46 s. The warning is logged 20 times at most.
- **Touch is needed for a new game:** after the name, EDIT EMBLEM wants a drawing (one stroke will do) and a tap on OK
  (128, 131). A, START and the d-pad do nothing there, and OK on a blank emblem does nothing. The touch-panel path (the
  game's own SDK 3.1 TP code, the layer's ARM7 tp.c, the samples at 0x027FFFAA) works as it is. On the MiSTer, L2
  held is now the touch screen: the bottom screen in the main place, the right stick moving the host's cursor, which
  the presenter draws, and R2 touching.
- **First area on the PC:** from no save, the sequence in `run_por.sh measure` gets through the first-boot format, the
  title, a new game (name "0", emblem, OK), the 1944 prologue and the forest dialogue, and into play: Jonathan walks
  into the castle grounds, the top-screen map fills in, X switches to Charlotte. The packaged build holds 60 fps
  under the emulated driver on the PC, with 53–56 in two cutscene stretches. Saving in a save room isn't tested yet.
- **No stylus needed for the emblem (DoS's IPS did the same for its name entry):** `port/por_module/por_boot.c`
  patches overlay 25 each time it loads, after checking its words. EDIT EMBLEM is `func_ov025_022dae74`. Its OK
  (touch button 15) needs `func_ov025_022dc138` (any of the emblem's 128 bytes set) to pass, and its state 3 reads only
  B from the pad (`func_02058c20`: B or the back icon, from the buttons pressed this frame at `[0x020CA580]`+0x621E).
  The blank check now always passes, and its 13 freed words check B (result 2, back) or START (result 1, as OK).
  START on the emblem screen goes on with the emblem as it is, blank or drawn. Nothing changes in the ROM file.
  Found by a RAM diff before and after a stroke (`NITROSDK_PC_RAM_DUMP`, the host's test option), which gave the emblem
  bitmap, and the functions that read the touch point at `+0x6244`.

## First MiSTer runs (2026-12-23, `run_por.sh measure`)
- Logos and title at 60 fps (13 ms of CPU a frame). The forest dialogue (frames 6,000–13,400) at **31–33 fps**, 36 ms a
  frame, the sound gapping. Play from frame 14,000 at 57–58 fps, 22 ms a frame. Drawing is a small part (2D 1, 3D 3).
- **The streaming thread's VCOUNT spin:** with work queued (the scene's voices) the thread runs without sleeping, and
  between lines 183 and 224 it spins (see "M1"). Each spin held the CPU until the host stopped it, about 5 ms, and on
  the fixed clock the stop goes on only to the next event, so a voiced scene spun several times a frame. The loop's
  VCOUNT read (0x020617FC) is now a BL, through a jump-page slot, to `por_loader_vcount` (`por_boot.c`), which in that
  window waits for line 225 on the host's clock, taking the interrupts as OS_Halt does. On the PC the loop left the
  profile (the game's share 19% to 10%) and the dialogue went from 51–54 to 56–58 fps under qemu.
- Left in the PC profile of the dialogue: the host's 3D geometry (Execute, 10%) and its clock and display upkeep
  (ClockAt, pc_lcd_update, HwUpdate, TimeNs, 22% together), then the 3D port stubs. The measure run now profiles from
  frame 6,500 (`PROFILE_FROM`), so the next MiSTer run shows where the dialogue's time goes on the A9.
- **Second MiSTer run:** the dialogue unchanged (35 fps, 33 ms a frame) though the VCOUNT spin had gone. The A9
  profile: the game 9%, the host's clock and display upkeep and the ARM7 ticks most of the rest, all reached through
  the SDK layer's interrupt dispatch. Counting dispatches by thread (with the fixed clock the PC's counts are the
  MiSTer's): thread 2, the streaming thread, made some 8,400 a frame in the dialogue against 270 each for the main
  threads. Its loop (func_02061C9C) goes round at once while its pass (func_0206149C) says there is work, which while
  a voice plays is always (the voice stream, func_0206370C, locking mutexes and waking threads each pass). The loop's
  call to the pass now goes through `por_stream_pass_veneer` (`por_boot.c`): after a pass with work the thread waits a
  line of the DS's time and takes the interrupts. Its dispatches fell 60-fold, the sound of frames 0–9,000 is
  bit-identical, and the dialogue under the emulated driver went from 56–58 to 60 fps (16 ms a frame under qemu). Left
  in that profile: the host's 3D geometry (Execute 24%, the GX port 15%).
- **Third MiSTer run** (after the streaming fix): the dialogue at 60 fps, no sound gaps. Play in the castle grounds at
  52–58 fps, 22–24.5 ms of CPU a frame, the game's thread with no time left ("game waited 0.00 ms"). There the game
  draws ~510 sprite quads a frame by the 3D engine (func_0200370C: BEGIN, 4 × TEXCOORD, NORMAL, COLOR, VTX_16, END; the
  caller sets POLYGON_ATTR, TEXIMAGE and PLTT_BASE): ~12,800 port writes a frame, each through a gx_ports stub. Under
  qemu the game's thread took 12.5 ms a frame there, Execute 16.5% of the samples, the stubs ~12%, the mixer 6%.
- **NORMAL's lighting deferred** (host/gpu3d.c): it is worked out when a vertex takes it, or before any command that
  may change what it reads; a COLOR in between replaces it, as on the DS. Each of the quads' 2,060 normals a frame was
  lit and then thrown away. The GPU sums (textures, vertices, draws) and the sound of the 17,600-frame no-save run are
  the same as before to the byte. Under qemu: Execute 16.5% → 4%, the game's thread 12.5 → 11.3 ms a frame in play.
- Next, if play still drops: send func_0200370C's words to the 3D intake without the stub for each.
- **Fourth MiSTer run** (the lighting deferred): play 57.5–59.8 fps, 54–56 from frame 16,750. The `.frames` file: the
  game's thread 16.1 ms a frame on average in play (90% 17.2, max 19.9), 66 of the 95 late frames its own.
- **Thread switches without a system call** (host/fiber.c): libc was ~11% of the game core's samples, and copies are
  small (~600 calls, 350 KB a frame). The main thread waits for vblank by sleeping until an interrupt, and the line
  interrupt wakes it each line: 263 idle → main switches a frame, ~526 in all, from the title on. glibc's swapcontext
  sets the signal mask with a system call at each one. On ARM a switch is now `pc_fiber_swap_stacks` (r4-r11, d8-d15
  and the stack). Same GPU sums and sound over the 17,600 frames; the unpaced headless run 108 → 208 frames a second
  under qemu, the game's thread in play 11.3 → 11.0 ms there (qemu's system calls are cheap; the A9's aren't).
- **The sprite quad in the module** (`por_sprite_quad`, `por_boot.c`): func_0200370C's entry jumps to C that works out
  the same 25 words and writes them through the SDK layer's register path, without a gx_ports stub for each. Its first
  three words are checked first. Same GPU sums and sound over the 17,600 frames. Under qemu in play: the game's
  thread 11.0 → 10.8 ms a frame on average, its longest frame 26.6 → 18.9 ms; the stubs left the profile.
- **Tour** (`run_por.sh tour`, the user's request: speed in many places, bosses too): ten places, a minute each, from
  file 1 of the user's save, walking, jumping and attacking. The module's test room (`POR_TEST_ROOM`, `por_boot.c`)
  does DSVEdit's room test (asm/por_room_test.asm): overlay 27's state function (0x022E01A0) becomes one that sets the
  game state to 0, loads the save (0x02042FA4) and writes area, sector, room and position at 0x021119AA-0x021119C0.
  The module's libc has no environment, so the host copies the setting to 0x01FF1FC0, past the jump slots. On the PC
  every one of the ten rooms loads at frame 22. A character from early in the game dies in most of them; the game then
  loads the room again, and part of the minute is the Game Over screen, so the summary gives each place's lowest five
  seconds as well as its average. `tools/por_rooms.py` lists the boss rooms (`tools/por_rooms.txt`) from the
  extracted ROM by DSVEdit's room layout. No HP address was found (DSVEdit has none for the player).
- **Fifth MiSTer run** (fibers and the sprite quad): play in the castle grounds 59.9 fps, the game's thread 14.5 ms a
  frame on average (16.1 before; 90% 15.6, max 18.3), 46 late frames in 3,700, 11 of them the game's. The first tour
  (`por-20261223-224600`): 57.1–60.0 fps by place; the slowest, City of Haze (1:0:10), the game's thread 16.0 ms at
  the median there. But the character died again and again in it: the test room's save is loaded without its HP put
  in place (the HUD shows 0).
- **HP in a test room:** at 0x0211216C, halfwords HP, max HP, MP, max MP (128, 128, 80, 80 in a new game; 0, 128, 5,
  80 in a test room), found by RAM dumps against the HUD. In a test room the module makes HP and MP their maximums at
  every vblank (`pc_debug_vblank`). On the PC all ten places now play their minute through, the bosses fighting.
- **Second tour** (`por-20261223-231138`, the character can't die): by place 57.5–60.0 fps, lowest five seconds 56.4
  (City of Haze 1:0:10), 56.5 (Death 0:7:2), 56.7 (Dullahan 1:2:11). In the City of Haze room the game's thread is
  16.1 ms a frame at the median (90% 16.9, max 19.7); 78 of its 86 late frames are the game's.
- **The sprite quad writes the ports directly:** the host puts `pc_gpu3d_port_write` and `pc_dma_run_pending` at
  0x01FF1FB8 (`nsp_mister.c`), and `por_sprite_quad` calls them, as the game's stores do through gx_ports.c, instead of
  `pc_hw_reg`'s storage slot and its flush. Same GPU sums and sound over the 17,600 frames. In the City of Haze room
  under qemu the register path went from 8.4% to 5.4% of the samples. The tour now keeps a profile of each place.
- **M4, the movie:** `mv/vamp.vx`, the only VX file, is the opening movie. It plays by itself when the title screen is
  left alone (from frame ~2,300 with a save, about 50 s, then the title again), and it draws right on the PC. Its
  decoder runs from ITCM (func_01ffdb80, func_01ffd554, func_01ffd2ec are the top game functions). Under qemu the
  game's thread is 3.5 ms a frame on average while it plays (max 12.1), against ~11 ms in play there, with no late
  frames.
- **M4, the title's menus:** RANKING shows the local records, without the network. SHOP MODE asks for a file first
  ("You must create saved game data before using this mode"), and none of the PC test saves has one (the file select
  says NEW GAME for every slot; the test room loads slot 0 even so). Its wireless and Wi-Fi paths need a save with a
  game file.
- **A finished save** (the user's, from the web, a DeSmuME `.dsv`: the 64 KB save then a 122-byte footer; the save is
  its first 65,536 bytes; `*.dsv` is git-ignored): files 1 and 2 cleared, 100%, level 99. The title menu then has
  GAME START, SOUND MODE, RANKING, OPTIONS, BOSS RUSH MODE, CO-OP MODE and SHOP MODE.
- **M4, the network:** Nintendo WFC (the shop's PURCHASE, and co-op) stayed at "Connecting to Nintendo Wi-Fi
  Connection... Please wait a moment" for good, the game idle. NitroWiFi's search for an access point calls
  WM_StartScanEx, and wm_nitro.c (the radio nobody is in range of, which ntrtwl's headers select) had no
  WM_StartScanEx, WEP keys, DCF or beacon indication: the game's own code sent the command to an ARM7 that never
  answers. wm_nitro.c now has them: a scan of the channels asked for ends with nobody found once its time is up, the
  keys and the indication are taken, DCF is refused as when not connected. 138 functions patched (7 more). WFC now
  ends with "No access point in range. Please try again." and error code 50099, then the title, as on a DS with no
  access point. Local wireless: the shop opens (OPEN YOUR SHOP, PURCHASE); co-op as player 1 ("Looking for Player 2")
  ends with "Wireless connection error." and the title (a DS would wait until cancelled; nobody can ever join here).
  The shop's menus take input only from ~1.5 s after they show.
- **M6, the bonus modes:** DSVEdit's `por_unlock_everything.asm` names every check of the unlocks in the menus
  (overlays 25, 26, 32): each reads the byte at 17 of the system data that func_020432AC gives (0x0213D348): 0x40
  the game beaten, 0x02 Richter, 0x04 the Sisters, 0x08 Old Axe Armor, 0x10 the sound mode. `POR_UNLOCK=1` (a PC
  test setting, handed over at 0x01FF1FB4 as the test room is) sets them at every vblank. With it a new game offers
  JONATHAN, RICHTER, SISTERS and OLD AXE ARMOR, then NORMAL/HARD and the name; each of the three bonus modes starts in
  the forest and walks, jumps and attacks on the PC. With the finished save: Boss Rush (course select, the fights),
  the sound mode and the options open and work.
- **Third tour** (`por-20261224-005342`, with the finished save): 59.7-60.0 fps everywhere; the City of Haze room's
  game thread 13.3 ms at the median (16.1 before the direct port writes). But a finished save has every boss beaten,
  so its boss rooms were empty (only Dracula fights): a test room from an empty file (file 6) has them.
- **Rooms chosen by a scan** (the user's criteria: big, many enemies or sprites, 3D, transparency, scaling):
  `tools/por_room_stats.py` lists every room's size in screens (its largest layer), enemies and entities, and
  translucent layers (opacity under 0x1F) from the extracted ROM by DSVEdit's layout (room word 2, 4 layers of 16
  bytes, opacity at +2). In a test room the module reports frames 150-269 (`por-scan:` lines): sprite quads a frame,
  BLDCNT, the 3D fog and alpha bits, and an affine BG rotated or scaled on either screen; the 3D polygons come from
  the GPU frame log (RAM_COUNT is only brought up to date when the game reads the 3D status). 702 rooms of areas 0-8
  on the PC in ~7 minutes: every room blends (the HUD) and has 3D alpha on, none uses fog or an affine BG, so the
  game's rotation and scaling are its own polygons. Biggest 0:5:2 and 0:5:4 (5x4, 15 and 14 enemies); most sprite
  quads 4:0:6 (839 a frame); most 3D beyond sprites among rooms of 2+ screens 0:9:3 (516 polygons); the heaviest
  rooms are save rooms (3:0:23, 1,204 polygons, 9.0 ms under qemu). Bosses: Dracula (0:9:1), Brauner (11:0:0, after
  his cutscene), Mummy Man (4:1:8) and Death (0:7:2) fight from a test room; Legion (5:2:12) and Behemoth don't
  (their fights start on entering), Boss Rush's Legion (10:1:5) does.
- **Fourth tour** (`por-20261224-100141`, the chosen rooms from file 6): the keep's stairway (0:9:3) 46.8 fps, the
  game's thread 19.9 ms at the median; Sandy Grave 3:0:19 57.1 (16.1 ms), Dracula 58.0, Death 58.4, the portraits
  58.2; the rest 59.8-60.0. On the A9 in the stairway the host's 3D path is about a third of the game core
  (pc_gpu3d_emit 11.1 %, Execute 5.4, Vertex 3.6, the port writes and Fetch ~7), libc 12.4 % (unnamed: the MiSTer's
  libc), the sound mixer 7.0, the game's own code 5.8.
- **Clipping by the planes crossed** (host/gpu3d.c, pc_gpu3d_emit): in the stairway ~830 polygons a frame reach it,
  58 % cross a plane, 1.24 planes each, and every one was clipped by all six (ClipPlane copying its vertices each
  time). Each vertex now has the planes it is outside of: a polygon beyond one plane is dropped (clipping left
  nothing), and one that crosses is clipped by those planes alone (against a plane every vertex is inside, ClipPlane
  gives them back as they are). A wide frame is clipped as before. Same GPU sums and sound in the stairway and the
  portrait hall a minute each; under qemu the stairway's game thread 11.16 -> 10.90 ms at the median.
- **The wireless tick idle** (wm_nitro.c): pc_arm7_wm_tick looked at its 16 answer slots at every tick, 0.8 % of the
  game core on the MiSTer with nothing wireless; it now returns while none is waiting. Same GPU sums; the sound is the
  same for 134 s of the 17,600 frames, then shifted in time (no second louder or softer by more than 0.2 %): the fixed
  clock moves at each host call, and the tick no longer asks the time.
- **The stairway's libc, by name** (the MiSTer's libc.so.6, its exported names; nsp_prof.py reads it from the folder):
  of its 12.4 %, 3.4 % is `__libc_do_syscall`, 3.3 memcpy, 3.3 the tour's own button list (vsscanf, rawmemchr and
  strtol: NITROSDK_PC_AUTOPRESS was read again whole at each poll), 1.0 memcmp. memcpy is mostly the frame handed to
  the second core (dos_gpu_frame_take and dos_gl3d_hold, ~270 KB a frame: "take" 0.6-0.7 ms in the log).
- **The button list is read once** (host/input.c), into an array: same presses, same sums and sound.
- **The clock from the A9's global timer** (port/nsp_mister/fast_clock.c): SDL_GetTicksNS is a system call on the
  MiSTer, and the host reads the clock at each timer and display register access. The 64-bit global timer the two
  cores share (0xFFFEC200) is read through /dev/mem, its rate measured against the kernel's clock over 100 ms at
  start; the host's stream clock (pc_stream_clock) takes it. Without /dev/mem (the PC) or with DOS_FAST_CLOCK=0 the
  clock stays SDL's. The log says the rate and how far the two clocks are apart after 20 ms.
- **The mixer** (host/sound.c, MixBlock), ~10 % of the stairway on the A9 with its sample reads (Fetch 3.5 %):
  - each channel's data is looked up in the memory map once a block (512 frames), where it all lies in one place,
    not at every sample;
  - the interpolation's division of doubles at each channel's every frame (some 30 cycles on the A9) is the period's
    reciprocal, worked out once a block, with the quotient then made exact by integer products.
  Same sound and sums in the stairway, the portrait hall and the 17,600 frames. (One run of the 17,600 frames had
  other GPU sums at its logos and in the forest; the same build run again had the old ones: the check runs are not
  always alike.)
- **The geometry engine on a thread of its own** (host/gpu3d.c; the second core on the MiSTer, at the drawing thread's
  priority). The stairway sends ~12,000 3D commands a frame (2,190 COLOR, 3,140 TEXCOORD, 3,170 vertices, 955
  NORMAL, 631 BEGIN and END, 566 POLYGON_ATTR...), each carried out on the game's thread. The intake stays there and
  hands whole commands to a ring; the geometry thread carries them out in order. The game's thread waits for the ring
  at the vblank, a cut, a wide capture and any 3D status read but GXSTAT's. GXSTAT is read ~114 times a frame, mostly
  by the display-list sender at 0x0209e428 (it waits for "FIFO less than half full" and sets the FIFO's interrupt
  mode): it waits only while the ring holds a command that changes what it shows (0x11-0x14, the stacks; 0x70, the
  box test). Left: ~15 waits a frame, ~140 words each, of ~30,000. Same sums and sound in the stairway, the portrait
  hall and the 17,600 frames. Under qemu the stairway's game thread 9.18 -> 8.13 ms (90 %: 11.2 -> 9.1).
  NITROSDK_PC_GPU3D_THREAD=0 carries the commands out at once, as before.
- **The ring handed over every 64 words** (and whenever the game's thread waits for it), not at every command: each
  handing over takes barriers (Submit was 8 % of the stairway under qemu). Same sums and sound; the stairway's game
  thread 8.13 -> 7.91 ms under qemu. The ~15 waits a frame left are all GXSTAT reads with a stack command in the ring
  (the display-list sender after a list with MTX_PUSH/POP), ~70 commands each: ~0.2 ms a frame on the A9.
- **The geometry thread above the drawing** on core 1 (nice -15 against the drawing thread's -10): the game waits for
  the ring at the vblank, the drawing has a frame. (A check run of the portrait hall sometimes ends a frame early, its
  last line of sums missing; the frames drawn are the same.)
- **Sixth tour** (`por-20261224-114820`, 3c115c1): nine places 59.8-60.0 fps, the stairway 51.2 (was 46.8; game
  CPU per shown frame 27-30 ms with the drawing's). The clock read the A9's timer at 200.000 MHz, 2 us from the
  kernel's after 20 ms. **The stairway hung after 1,452 frames**: no frame for 10 s, the game's thread running
  (backtrace in the sound's write to /dev/MrAudio, from pc_sound_advance), the geometry thread asleep on its
  semaphore, the DS's clock stood at 24.27 s. The run ended before its profile was written. Cause not found: the
  ring's handing over and the clock read as right. A clock that went back (RealNs's subtraction underflows) or leapt
  would have the sound driver catch up for hours, which fits. Guards, which say so in the log when they act:
  - the port's clock never goes back, and a step back or a leap of over 2 s is logged (host/stream.c);
  - the sound driver more than 250 ms behind goes on from now (snd.c), and the mixer skips more than 250 ms at once
    (sound.c);
  - a wait of over 100 ms for the geometry thread logs the ring's state and wakes the thread again.
  Same sums and sound in the checks. (A check run's first frames sometimes differ at the logos, with any build.)
- **Seventh and eighth tours** (f1dbf60): the stairway hung again, after 206 frames, and with DOS_FAST_CLOCK=0 after
  1,720: not the clock. No guard said anything. Each time: the game's thread running, caught in the sound's write
  (non-blocking), the geometry thread asleep, the DS's clock still mid-frame, IE 0004000b with IF 00200002 (an hblank
  interrupt waiting). The frames before are ordinary. The other places 59.8-60.0 fps; the stairway 50.9.
  On the PC the stairway doesn't hang: the check runs (emur.sh) are on the fixed clock; on the real clock, six at a
  time on two cores, it doesn't either (the sound driver falls 250 ms behind there now and then, from the cores being
  shared, with the geometry thread or without).
- **For the next hang:** 2 s into it the profile starts again (nsp_mister.c sends SIGUSR2 when pcprof is loaded), and
  the stop writes it (crash.c calls pcprof_flush) with the geometry ring's state.

### Ninth runs: the stairway alone, with and without the geometry thread (2026-12-24)
- With the thread (ebd383b) the stairway hung again: the game's thread running, the ring empty (written = handed =
  done) and the worker asleep. Without it (`NITROSDK_PC_GPU3D_THREAD=0`) three passes ran with no hang at 55.8 fps
  (lowest 5 s 53.5), against 51 with it: the second core, which draws, has no room for the 3D commands as well.
- So the geometry thread is now off unless `NITROSDK_PC_GPU3D_THREAD=1`. The hang's cause stays unknown; it is not the
  global-timer clock (it hung with `DOS_FAST_CLOCK=0` too) and none of the clock or sound guards fired.
- The SIGUSR2 profile restart at 2 s into a stall is removed: it printed hundreds of times and upset the run.
- The A9 profile without the thread: host 63 %, libc 14 % (memcpy 5.7 %), GL 9 %, pc_sound_advance 8.2 %, Execute 5 %,
  pc_gpu3d_emit 4.8 %, Fetch 3.9 %, Vertex 3.4 %. Game CPU 16.6 ms median, 17.9 at 90 %.
- The mixer: a channel's block whose data lies in one place is now mixed by one loop over locals for each format
  (Step, Fetch and SampleBlock written out, no call per sample). Picture and sound byte-identical in all three checks.
- The keep's stairway's port stores, counted on the PC: 11,500 a frame through the stubs, 3,800 by DMA. 7,100 of the
  stubs' come from one function, func_02067940, the strip drawer (two halves of 32 quads, each POLYGON_ATTR,
  BEGIN_VTXS, four times TEXCOORD, COLOR by func_0202BFE0 and VTX_16, END_VTXS), ~440 quads a frame; 1,770 more are
  its COLOR stores in func_0202BFE0. The module now draws it (por_strip_draw, port/por_module/por_boot.c), worked out
  as the game's code does, step for step, its words straight to the host's port writer; modes other than 0-2 run the
  game's code through a trampoline. The stairway's picture and sound are byte-identical; ~0.6 ms a frame on the A9 by
  the stubs' share of its profile.
- The 3D commands' parameters are gathered straight into what Execute reads while the commands are carried out at
  once: no copy for each command.
- The mixer by the A9's own profile (samples by address in pc_sound_advance): the hottest instructions were the
  exactness corrections after the interpolation's division, two loops of 64-bit products for every sample of every
  channel, some 17 % of the mixer. One product now confirms the estimate, which is off only where the quotient lies
  within ~2^-35 of a whole number; the loops are left for that case. A sample equal to the one before needs no
  interpolation. Picture and sound byte-identical.
- The stairway check (cc.sh) varies between runs of the same build: its sound came out 1806ef7c... instead of
  348a838f... twice, and its picture sum once differed; a rerun gives the baselines.

### The stairway on a 3DS, and the drawers' whole commands (2026-12-24)
- On the user's 3DS (the cart, from a save made by the port in the keep's save room 0:10:3) the stairway runs smooth,
  so the port's 59.2 fps there is the port's own. Its late frames are the game's thread at 16.5-19 ms; the 3D castle
  in the background (~660 polygons, half of them the strip drawer's) is what makes the room heavy.
- The module's sprite quad and strip drawer now hand the host whole commands (pc_gpu3d_command, through a pointer at
  0x01FF1FB0, below the unlock setting), as their words at the ports add up to, instead of one word at a time through
  the port writer. Picture and sound byte-identical in all checks; under qemu the stairway's game thread went from
  11.2 to 6.8 ms a frame (qemu makes calls through pointers dear; ~0.5 ms expected on the A9).

### The mixer on the second core (2026-12-24)
- The whole-command call gained nothing to speak of on the MiSTer: the port writer's 3.0 % became 0.5 % and
  pc_gpu3d_command's 2.0 %; the stairway ran at 58.9 fps (game CPU 15.5 ms median).
- The mixer (~2 ms a frame of the game's thread there) now runs on a thread of its own on the second core, above the
  drawing (host/sound.c, PostJob). The game's thread hands over a job for each stretch of output: the playing
  channels' registers and a copy of the very bytes the stretch takes. It works out by itself where each channel is and
  when a one-shot ends (timer, length, frames), which is all it reads back, so unlike with the geometry thread it never
  waits, but for a full ring (16 jobs, ~80 ms). Capture, the output selector and unmapped data are mixed on the game's
  thread after a drain; none of the test runs had any.
- On by default on the MiSTer; NITROSDK_PC_SOUND_THREAD=0 turns it off. On the PC only with 1.
- Sound byte-identical with and without the thread: the 17,600-frame run (voices included), the stairway and the
  portrait hall. Five real-clock runs of the stairway, 5,600 frames each, with it: no hang. Under qemu the game's
  thread takes the same time either way, so the gain is for the MiSTer to show.
- The host pins its helper threads to CPU 1, so parallel real-clock runs on the PC share it and their frame rates
  mean nothing.
- On the MiSTer (af3ce6e): the stairway at 59.9 fps in four runs (lowest 5 s 59.2), its game CPU 13.4 ms median
  (15.5 before), none of its late frames the game's; all ten places 59.9-60, no hang in 13 runs.
- Borders: the user's five DS frames replace the DS Lite one, as the user made and cleaned them. The opening
  (x 64-575, y 48-431) has to be fully transparent, because the border is drawn over the game's picture.

### Two faults found while porting Order of Ecclesia (2026-12-24)
- **Watchdog, false hangs:** `WatchFrames` counted ten `sleep(1)` as 10 s, but the profiler's SIGPROF (`measure`, `tour`)
  ends a sleep early. It now goes by the clock. Forced on the PC (sleeps cut to 0.2 s, a stall of about 5 s): v0.9.0 ends the
  run with "no new frame for 10 s", the new build plays on, and a real stop is still caught. By itself it didn't
  happen in PoR: 0 of 6 profiled starts of v0.9.0.
- **A thread switch inside `pc_arm7_tick`:** a word sent to the ARM9 let interrupts in, and one that woke another thread
  switched to it with the tick half done and its flag set. In PoR this happened some 12,000 times in the 17,600-frame
  run, each time short, so the sound alarms never stopped for good. Interrupts now stay masked in the tick
  (`pc_os_run_masked`).
- **Output against v0.9.0:** picture identical in all three checks, sound identical in the stairway and the portraits'
  hall. In the 17,600-frame run the sound differs, the same way each time, in two places of one 5 ms driver period
  (frames 8141 and 11654, in the voiced dialogue). At 11654 v0.9.0 played wrong samples and jumped by 825 where the
  right ones resumed; the new build joins smoothly. At 8141 both are smooth, so which is right isn't known. New baseline
  of that run: picture 30d81e4b, sound ef7f679f.
- **Soak:** seven paced runs (0:9:3 and 0:11:0 twice, 0:7:2, 9,000 frames of the story twice), 60 fps, no hang.
- `tools/check` (from OoE) has the gate, soak and timing scripts, `port.env` PoR's settings; the save is a copy at
  `~/por-mister/src/test-saves/tour.sav`. CHECK_HOST and CHECK_MODULE take another build's binaries.

### Two more from Order of Ecclesia (2026-12-25)
- **A button stuck for the whole run:** SDL opened the real pad beside our "MiSTer gamepad" and read once what was held on
  it. MiSTer's main program keeps that pad to itself, so the release never came. `InputOpen` (mister_present.c) now has SDL
  ignore every pad but ours. Checked under qemu with SDL's own Linux driver and a made-up pad with a button held: opened
  and stuck without the hint, not opened with it. (SDL's virtual pads skip the ignore list, so they can't test this.)
- **Faster `Decode`** (gpu3d_gl.c): one loop per texture format, for the late frames when a new room's textures load.
  1,500 random textures decode the same as before; the gate's picture and sound are identical (story 30d81e4b, ef7f679f).
- On the MiSTer (v0.9.0-1-gdeb53b2, 2026-12-25): the log shows only our pad opened, where the five earlier logs show the
  real one too; 59.1 to 60 fps over 8,700 frames of play. The doors are not timed on their own yet. OoE's 16-bit textures (`DOS_GL_TEX16`) were not taken over.

### Thin lines between tiles at fill (2026-12-25)
- Found through DoS's GitHub issue 1; the causes and the fix are in DoS's `docs/native-port-plan.md` ("Thin lines between
  tiles"). Mirrored tiles, corners a little off the pixel, and Pinedra's two samples a pixel gave lines at 2.5x.
- `FitAxis`, `FitQuad` (gpu3d_gl.c) and `Side`, `Sides` (gpu2d_gl.c) put quads shown texel for pixel on whole window pixels.
- Four rooms, four frames each, with Mesa at 2.5x, pixels in lines before and after: 0:11:0 1,033 -> 0; 0:3:4 1,762 -> 0;
  0:5:2 1,431 -> 0; 0:9:3 236 -> 240, its 3D castle, which is left alone. Not checked with Pinedra's model for PoR.
- On the MiSTer the first version (a93b9e2) held 59.1 to 60 fps in two logs, 15,600 frames of play. It left a gap a pixel high
  beside scaled pieces of a sprite (OoE showed it); their sides now go by the same rule. That version is not tested there yet.
