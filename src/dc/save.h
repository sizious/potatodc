#ifndef POTATODC_SAVE_H
#define POTATODC_SAVE_H

#include <stdint.h>
#include <stddef.h>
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
/* The VMU to use, chosen in the menu: 0 = Auto (the one that has the save,
   else the first one found), 1..8 = A1, A2, B1 ... D2 only. Used for saves
   and for Copy to VMU. */
void        save_set_card(int c);
int         save_get_card(void);
const char *save_card_name(int c);              /* "Auto", "A1" ... "D2" */
/* The VMU to write to now (the chosen one, or the first one found), or NULL */
struct maple_device;
struct maple_device *save_card(char where[3]);
/* The VMUs plugged in, e.g. "A1 B1"; returns how many */
int         save_cards_present(char *out, size_t size);
/* PotatoDC's settings file (POTATODC.SYS) on a VMU; the payload is main.c's.
   settings_read: from the first VMU that has it (A1 ... D2); returns the
   payload length (copied to out, up to max) or -1, and where / port / unit.
   settings_write: to port/unit if it is there (port -1: none), else to the
   VMU chosen in the menu (Auto: the first one it fits on); 0 written (where,
   port and unit say where), -1 no VMU, -2 not written (full?). */
int         settings_read(uint8_t *out, int max, char where[3], int *port, int *unit);
int         settings_write(const uint8_t *data, int len, char where[3], int *port, int *unit);
/* The running program's file with its saves (flash), or NULL. */
const uint8_t *save_current(const vmue_state *vmu, uint32_t *size);

#endif
