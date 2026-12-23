// por-mister: the PoR module's own parts (port/por_module), apart from NitroSDK-PC's SDK layer
#ifndef POR_MODULE_H
#define POR_MODULE_H

#include "nitrosdk_pc/host_api.h"

extern const PcHostApi *pc_host;

// A game function whose entry jumps to the module's C: its DS address, with bit 0 set for Thumb
typedef struct PorPatch {
    unsigned int addr;
    void *fn;
} PorPatch;

// Made by tools/por_module/gen_glue.py
extern const PorPatch por_patches[];
extern const unsigned int por_patch_count;

// Code written to memory (overlays, the patches) runs only once the A9's instruction cache forgets the old bytes
void por_clear_code_cache(unsigned int start, unsigned int end);

// Moves the 3D ports' addresses in newly loaded ARM code to the host's alias (por_boot.c)
void por_redirect_gx_ports(unsigned int start, unsigned int end);
// Whether this is exactly where one of the ROM's overlays goes, logged when it is (por_boot.c)
int por_is_overlay(unsigned int start, unsigned int size);

#endif
