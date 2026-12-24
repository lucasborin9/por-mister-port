# Portrait of Ruin for MiSTer: what is in this folder, and whose

This port contains no game data. It needs your own dump of *Castlevania: Portrait of Ruin* (USA); the game's code and
data are read from it when the game starts. *Castlevania* and *Portrait of Ruin* are Konami's.
The borders are DS frames in five colors.

| Files | What | License |
| --- | --- | --- |
| `nitrosdk-pc`, `por_module.so` | NitroSDK-PC (by Alex Drum) with this port's changes and code | MIT, `licenses/NitroSDK-PC.txt` |
| `lib/libGL.so.1`, `lib/segv_report.so` | Pinedra GPU's driver and runtime, SDK 0.5.83 (by catallo) | GNU LGPL 3.0; source at github.com/catallo/pinedra-gpu |
| `core/PinedraSDK.rbf` | Pinedra GPU's core 1.6.3, the SDK's (by catallo) | GNU GPL 3.0; source at github.com/catallo/pinedra-gpu |
| `launcher.sh` | Pinedra SDK's standalone launcher, unchanged | as the Pinedra SDK |
| `lib/libSDL3.so.0` | SDL 3 | zlib, `licenses/SDL3.txt` |
| the scripts, `borders/` | this port | |

The port's source: based on github.com/lucasborin9/dos-mister-port (Dawn of Sorrow); this port's isn't published yet.
