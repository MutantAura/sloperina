/* Shared by the module and the IPS generator: the module only installs its frame hook when
 * the patch in the game is the one it was built with. Bump when the stub or site changes. */
#ifndef OOTGZ_VERSION_H
#define OOTGZ_VERSION_H

#define OOTGZ_PATCH_VERSION 7 /* 6: the no-void stub; 7: the trail stub */
#define OOTGZ_MARKER        "OOTGZ\0\0\0"  /* at cave_start, followed by u32 patch version and game revision */
#define OOTGZ_STUB_OFF      0x40           /* stub at CAVE_START + this */
#define OOTGZ_STORES_OFF    0x80           /* the lock stubs from here: the X+Y stub, then one per z64hd_store */
#define OOTGZ_NO_VOID_OFF   0x200          /* the void-out decision's stub (after the lock stubs' 0xB0 bytes) */
#define OOTGZ_TRAIL_OFF     0x240          /* the trail stub (trail.c): 68 instructions */
#define OOTGZ_TRAIL_ORIGINAL 0x6D010F44u   /* stp d4, d3, [x26, #0x10]: the instruction at trail_site */

/* Optional direct-hook stubs (--longshot): for ahead-of-time lifted builds where PLT stubs are static
 * tail calls and runtime GOT writes do not fire. Flag word sits at cave_start + 0x10. */
#define OOTGZ_FLAGS_OFF        0x10
#define OOTGZ_FLAG_DIRECT_HOOKS 1u
#define OOTGZ_DIRECT_STUBS_OFF 0x380       /* 7 stubs x 20 bytes = 0x8C bytes (well within cave_end) */
#define OOTGZ_SLOT_NVN         0
#define OOTGZ_SLOT_HID_BASE    1           /* 5 slots: FullKey, Handheld, JoyDual, JoyLeft, JoyRight */
#define OOTGZ_SLOT_COMMIT      6
#define OOTGZ_DIRECT_SLOT_COUNT 7

#endif
