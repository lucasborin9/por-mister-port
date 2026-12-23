// dos-mister: the DoS module's own parts (port/dos_module), apart from NitroSDK-PC's SDK layer
#ifndef DOS_MODULE_H
#define DOS_MODULE_H

#include "nitrosdk_pc/host_api.h"

extern const PcHostApi *pc_host;

// A game function whose entry jumps to the module's C: its DS address, with bit 0 set for Thumb
typedef struct DosPatch {
    unsigned int addr;
    void *fn;
} DosPatch;

// Made by tools/dos_module/gen_glue.py
extern const DosPatch dos_patches[];
extern const unsigned int dos_patch_count;

// Code written to memory (overlays, the patches) runs only once the A9's instruction cache forgets the old bytes
void dos_clear_code_cache(unsigned int start, unsigned int end);

// Moves the 3D ports' addresses in newly loaded ARM code to the host's alias (dos_boot.c)
void dos_redirect_gx_ports(unsigned int start, unsigned int end);
// Whether this is exactly where one of the ROM's overlays goes, logged when it is (dos_boot.c)
int dos_is_overlay(unsigned int start, unsigned int size);

#endif
