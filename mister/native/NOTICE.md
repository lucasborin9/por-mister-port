# Dawn of Sorrow for MiSTer: what is in this folder, and whose

This port contains no game data. It needs your own dump of *Castlevania: Dawn of Sorrow* (USA); the game's code and
data are read from it when the game starts. *Castlevania* and *Dawn of Sorrow* are Konami's. The borders use
Konami's promotional art and are included as fan work.

| Files | What | License |
| --- | --- | --- |
| `nitrosdk-pc`, `dos_module.so` | NitroSDK-PC (by Alex Drum) with this port's changes and code | MIT, `licenses/NitroSDK-PC.txt` |
| `lib/libGL.so.1`, `lib/segv_report.so` | Pinedra GPU's driver and runtime, SDK 0.5.83 (by catallo) | GNU LGPL 3.0; source at github.com/catallo/pinedra-gpu |
| `core/PinedraSDK.rbf` | Pinedra GPU's core 1.6.3, the SDK's (by catallo) | GNU GPL 3.0; source at github.com/catallo/pinedra-gpu |
| `launcher.sh` | Pinedra SDK's standalone launcher, unchanged | as the Pinedra SDK |
| `lib/libSDL3.so.0` | SDL 3 | zlib, `licenses/SDL3.txt` |
| `dos_no_required_touch_screen_v1.1.ips` | *No Required Touch Screen* patch by LagoLunatic (romhacking.net, hack #3408) | its author's |
| the scripts, `borders/` | this port | |

The port's source: github.com/lucasborin9/dos-mister-port.
