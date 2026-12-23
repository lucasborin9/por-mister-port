# WSL test scripts

Scripts the M6 work used from WSL (Ubuntu) with the `por-mister-build` docker container (`/src` = `~/por-mister/src`; not all renamed yet,
`/port` = this repo). Start each with `docker start por-mister-build >/dev/null`: WSL shuts down when idle. Run them from
msys/PowerShell as `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- bash /mnt/c/.../tools/wsl/<script>`. Several read
`~/dos-mister/src/frames/<name>.dosf` recordings, which hold game data: they stay out of git.

| Script | What it does |
|---|---|
| `build_host.sh`, `build_module.sh` | build the host (`/src/nsp-armhf`) and the PoR module (`/src/por_module.so`) |
| `swrun.sh NAME FRAMES PRESSES` | the host's software renderer under qemu, headless and unpaced, a screenshot every 120 frames (~1.7 frames/s) |
| `pk6.sh`, `smoke2.sh` | refresh the NitroSDK-PC patch and build `dist/dos-native`; start the package under qemu to 2,600 frames |
| `run1.sh NAME HOST FRAMES PRESSES CLOCK SAV env...` | a run under qemu; `PRESSES` as `@file.inputs` replays a MiSTer run (with its `.sav` and clock) |
| `emur.sh` (copy into the container's /tmp) | the host on Pinedra's real driver with its emulated device |
| `gf.sh` | the GPU's frames against the recorded software ones (`gpuframe-x64`) |
| `sheet.py`, `big.py` | contact sheets of a recording's software screens (small, every Nth frame / full size, chosen frames) |
| `lst.py`, `at.py` | a recorded frame's 3D polygons, grouped / those under a pixel |
| `cut.py` | chosen frames of a recording into a new one |
| `pinedra_model.sh` | recorded frames through Pinedra's bit-exact GPU model |
