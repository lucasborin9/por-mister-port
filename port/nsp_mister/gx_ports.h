// dos-mister: the 3D engine's command ports for the game's own ARM code (gx_ports.c)
#ifndef DOS_GX_PORTS_H
#define DOS_GX_PORTS_H

#include <stdbool.h>
#include <stdint.h>

// How far above the I/O registers the ports' alias lies. The same in port/dos_module/dos_boot.c and in the host's
// dma.c (patches/nitrosdk-pc-dos.patch)
#define DOS_GX_ALIAS 0x07000000u

// From the host's SIGSEGV handler: whether the fault was the game reaching a port, now taken care of
bool dos_gx_ports_fault(uintptr_t address, void *context);

#endif
