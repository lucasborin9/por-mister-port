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
