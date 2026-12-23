# Native ARM + Pinedra GPU Porting Guide & Reference Repositories (MiSTer FPGA)

This document consolidates the core repositories, architecture specifications, and real-world MiSTer FPGA native port examples discussed for building a native ARM + Pinedra GPU port (such as *Castlevania: Dawn of Sorrow*).

---

## 1. Core Pinedra GPU & SDK Repositories

* **Pinedra GPU (Core, Spec, Driver & SDK):** [https://github.com/catallo/pinedra-gpu](https://github.com/catallo/pinedra-gpu)
  * Contains the SystemVerilog FPGA core, the OpenGL ES 1.1-class ARM driver (`libGL.so.1`), SDL2 runtime build scripts (`ports/runtime/build.sh`), Docker cross-compilation environment (`driver/docker`), and bit-exact Python reference model.
* **Pinedra GPU Architecture Specification:** [https://github.com/catallo/pinedra-gpu/blob/main/doc/SPEC.md](https://github.com/catallo/pinedra-gpu/blob/main/doc/SPEC.md)
  * Defines the exact split between the host ARM Cortex-A9 CPU (matrix stacks, vertex transformation, lighting, clipping, command ring submission in DDR3) and the Cyclone V FPGA (32×32 tile binning, perspective-correct texturing, 4× MSAA resolve).
* **Pinedra GPU Release & Discussion Thread (MiSTer FPGA Forums):** [https://misterfpga.org/viewtopic.php?t=11141](https://misterfpga.org/viewtopic.php?t=11141)
  * Overview of the open-source Pinedra GPU release, Pinedra Collection launcher structure, and licensing details (GPL-3.0 core / LGPL-3.0 driver & SDK).

---

## 2. Target Game Decompilations & Recompilations (*Castlevania* DS)

* **Castlevania: Dawn of Sorrow Recompiled (`cdos-nintendods-recomp`):** [https://github.com/Neguchads/cdos-nintendods-recomp](https://github.com/Neguchads/cdos-nintendods-recomp)
  * Static AOT ARM9/ARM7 recompilation built with `ndsrecomp` into native C/C++. Includes optional patches to remove mandatory touchscreen Magic Seal drawing, widescreen/single-screen layout modes, and SDL3 integration.
* **DSVania Editor (`LagoLunatic/DSVEdit`):** [https://github.com/LagoLunatic/DSVEdit](https://github.com/LagoLunatic/DSVEdit)
  * Essential reference tool documenting the internal data structures, room layouts, entities, and graphics formats across *Dawn of Sorrow*, *Portrait of Ruin*, and *Order of Ecclesia*.

---

## 3. MiSTer FPGA Native Port Reference Examples

### Pinedra GPU 3D Ports (ARM + FPGA Rasterizer)
* **Capcom vs. SNK 2 (`gibletto/cvs2-naomi-dc`):** [https://github.com/gibletto/cvs2-naomi-dc](https://github.com/gibletto/cvs2-naomi-dc)
  * Reference implementation showing how a 6th-gen 3D/2D hybrid game runs natively on MiSTer's ARM CPU with Pinedra GPU rendering, including packaging scripts (`cvs2_setup.sh`) and `MiSTer.ini` integration.
* **Marvel vs. Capcom 2 (`gibletto/mvc2-naomi-dc`):** [https://github.com/gibletto/mvc2-naomi-dc](https://github.com/gibletto/mvc2-naomi-dc)
  * Companion Pinedra GPU port with detailed MiSTer installation documentation (`ports/MISTER.md`) illustrating how ports hook into `Pinedra Collection.rbf`.
* **Ikaruga (`hellothere96/ikaruga-mister`):** [https://github.com/hellothere96/ikaruga-mister](https://github.com/hellothere96/ikaruga-mister)
  * Additional Pinedra GPU 3D port example on DE10-Nano.

### ARM-Only Software/2D Ports (No Pinedra Required)
* **Street Fighter III: 3rd Strike (`kimchiman52/3s-mister-arm`):** [https://github.com/kimchiman52/3s-mister-arm](https://github.com/kimchiman52/3s-mister-arm)
  * Native ARM port derived from the PS2 *3rd Strike* decompilation (`crowded-street/3sx`). Demonstrates how to build a custom MiSTer HPS wrapper (`MiSTer_3S-ARM`), native video/audio FPGA bridge (`3S-ARM.rbf`), and SDL3 ARM binary without needing 3D GPU acceleration.
* **Sonic Mania MiSTer (`kimchiman52/sonic-mania-mister`):** [https://github.com/kimchiman52/sonic-mania-mister](https://github.com/kimchiman52/sonic-mania-mister)
  * Another example of a native 2D C++ decompilation port running on MiSTer's ARM Cortex-A9.

---

## 4. Hardware Architecture Summary for Your Port

| Subsystem | DE10-Nano Resource | Role in a Native DS / 6th-Gen Port |
| :--- | :--- | :--- |
| **Game Logic & Audio** | Dual-core ARM Cortex-A9 (800 MHz) | Executes recompiled C/C++ game code, physics, and audio mixing under MiSTer Linux (`armv7l`). |
| **3D & Sprite Rendering** | Cyclone V FPGA (`Pinedra GPU`) | Receives OpenGL ES 1.1 draw calls from the ARM driver; renders textured quads and 3D boss geometry at 60 FPS. |
| **Main RAM & Framebuffers** | 1 GB DDR3 (Shared HPS Memory) | Holds game assets, recompiled code, and Pinedra vertex/command ring buffers. |
| **128 MB SDRAM Module** | FPGA Secondary RAM | **Not required** for native ARM + Pinedra ports. |

---

## 5. Recommended Next Steps for *Dawn of Sorrow* on MiSTer

1. **Inspect `cdos-nintendods-recomp` Renderer Abstraction:** Locate the D3D12/Vulkan rendering backend and isolate 2D background tilemap draws, OAM sprite batches, and 3D engine polygon submissions.
2. **Map DS Graphics to OpenGL ES 1.1:** Submit 2D layers and sprites as orthographic textured quads (`glDrawArrays`) and route 3D boss meshes directly through Pinedra's fixed-function pipeline.
3. **Cross-Compile Using Pinedra's Docker Toolchain:** Use the `pinedra-arm` Docker image from `catallo/pinedra-gpu` to build `armv7l` binaries linked against Pinedra's `libGL.so.1` and SDL2/SDL3 runtime.
4. **Adapt Dual-Screen & Touch Logic:** Enable the existing single-screen / map-toggle layout options and Magic Seal button-bypass patches from `cdos-nintendods-recomp` for controller-only play on a TV or CRT.
5. If possible adapt some of the settings in pc port of Dawn of Sorrow inside the porting core options
