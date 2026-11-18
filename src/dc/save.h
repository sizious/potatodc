#ifndef POTATODC_SAVE_H
#define POTATODC_SAVE_H

#include <stdint.h>
#include "../core/vmu.h"

/* Game saves on a real VMU, see save.c. */

/* A program was loaded: remember it, apply its save if a memory card has one. */
void        save_start(vmue_state *vmu, const uint8_t *vms, uint32_t size, const char *desc);
/* Every frame while it plays: writes the save 2 s after the last flash write.
   busy = do not touch the memory cards now. Returns 1 saved, -1 failed, 0 nothing. */
int         save_poll(vmue_state *vmu, int busy);
/* Write now if anything is unsaved (program stops, PotatoDC exits). */
int         save_flush(vmue_state *vmu);
/* Flush and forget the program. */
void        save_stop(vmue_state *vmu);
/* "Save: VMU A1", "Saving...", ... for the play screen */
const char *save_status(void);
/* The running program's file with its saves (flash), or NULL. */
const uint8_t *save_current(const vmue_state *vmu, uint32_t *size);

#endif
