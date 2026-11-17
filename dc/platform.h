#ifndef POTATODC_PLATFORM_H
#define POTATODC_PLATFORM_H

void storage_mount(void);       /* /sd and /ide (FAT, read-only), normal mode only */
int  storage_has_dcload(void);  /* started from dcload: /pc exists, exit returns to it */

const char *exit_target_name(void);   /* "GinBoot", "dcload" or "BIOS" */
void potato_exit(void) __attribute__((noreturn));

#endif
