#ifndef POTATODC_PLATFORM_H
#define POTATODC_PLATFORM_H

#include <stddef.h>

void storage_mount(void);       /* /sd and /ide (FAT, read-only), normal mode only */
int  storage_has_dcload(void);  /* started from dcload: /pc exists, exit returns to it */

/* Started by a Ginsu menu: executable path on the disc, e.g.
   "/cd/VMU_001/PNA.BIN" (retrieved from the Ginsu launch context); 0 otherwise. */
int  ginsu_self_path(char *out, size_t size);

const char *exit_target_name(void);   /* "GinBoot", "dcload" or "BIOS" */
void potato_exit(void) __attribute__((noreturn));

#endif
