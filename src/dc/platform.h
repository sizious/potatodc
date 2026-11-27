#ifndef POTATODC_PLATFORM_H
#define POTATODC_PLATFORM_H

#include <stddef.h>

/* The SH-4 cache line: buffers for DMA (textures, sound) and for the
   exit program copy are aligned to it */
#define CACHE_LINE 32

void storage_mount(void);       /* /sd and /ide (FAT, read-only), normal mode only */
int  storage_has_dcload(void);  /* started from dcload: /pc exists, exit returns to it */

/* Started by a Ginsu menu: executable path on the disc, e.g.
   "/cd/VMU_001/PNA.BIN" (retrieved from the Ginsu launch context); 0 otherwise. */
int  ginsu_self_path(char *out, size_t size);
/* Argument `index` of the Ginsu command line (0 = the executable, then what
   Ginsu.Command adds, e.g. "\VMU\POTATODC.BIN NOICE.VMS", quoted in GINSU.INI,
   -> 1 = "NOICE.VMS"), backslashes as slashes; 0 when there is none. */
int  ginsu_arg(int index, char *out, size_t size);
/* The Ginsu base path (Ginsu.Path) as a /cd path, e.g. "/cd/VMU"; 0 when none. */
int  ginsu_base_path(char *out, size_t size);

/* Exit goes to an exit program (GinBoot on a Ginsu disc): built with
   EXITPROGRAM=... (a file read at exit) or EXITPROGRAM_EMBED=... (embedded
   copy), or started by a Ginsu menu (GinBoot read from the disc) */
int  exit_has_program(void);
/* The exit program's file name, for the About screen, e.g. "1ST_READ.BIN" */
const char *exit_program_name(void);
const char *exit_target_name(void);   /* "the main program", "dcload" or "the Dreamcast menu" */
void potato_exit(void) __attribute__((noreturn));

#endif
