#ifndef POTATODC_SAVE_H
#define POTATODC_SAVE_H

#include <stdint.h>
#include <stddef.h>
#include "../core/vmu.h"

/* Game saves on a physical VMU; see save.c. */

/* Program loaded: initialize tracking and apply existing save if present on a VMU. */
void        save_start(vmue_state *vmu, const uint8_t *vms, uint32_t size, const char *desc);
/* Executed each frame during gameplay: commits save data 2 s after the last flash write.
   busy = do not touch the memory cards now (the copy screen is open). Returns 1 on save, -1 on failure, 0 if idle. */
int         save_poll(vmue_state *vmu, int busy);
/* Force write immediately if pending changes exist (e.g. program termination or exit). */
int         save_flush(vmue_state *vmu);
/* Commit any pending save data and reset tracking. */
void        save_stop(vmue_state *vmu);
/* Returns status string ("Save: loaded", "Save: saved", "Save: no VMU") for the HUD */
const char *save_status(void);
/* Target VMU selected in menu: 0 = Auto (VMU containing existing save,
   otherwise first available), 1..8 = specific slot (A1..D2). Used for saves
   and Copy to VMU. */
void        save_set_card(int c);
int         save_get_card(void);
const char *save_card_name(int c);              /* "Auto", "A1" ... "D2" */
/* Target VMU device for active write (configured slot or first available), or NULL */
struct maple_device;
struct maple_device *save_card(char where[3]);
/* String of detected VMUs (e.g. "A1 B1"); returns count */
int         save_cards_present(char *out, size_t size);
/* PotatoDC settings file (POTATODC.SYS) on VMU; payload defined in main.c.
   settings_read: reads from first VMU containing the file (A1..D2); returns
   payload length copied to out (up to max) or -1 on error, updating where / port / unit.
   settings_write: writes to specified port/unit (if port >= 0), otherwise to menu-selected
   VMU (Auto: first card with sufficient space); returns 0 on success (updating where,
   port, and unit), -1 if no VMU found, or -2 if write failed (insufficient space). */
int         settings_read(uint8_t *out, int max, char where[3], int *port, int *unit);
int         settings_write(const uint8_t *data, int len, char where[3], int *port, int *unit);
/* The running program's file with its saves (current flash contents), or NULL */
const uint8_t *save_current(const vmue_state *vmu, uint32_t *size);

#endif
