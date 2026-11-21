/*
 * vmu.h - Sega VMU (LC86K87) emulator core.
 *
 * C port of the DreamPotato core (C) 2025 Rikki Gibson, MIT License.
 * See LICENSE in the project root.
 *
 * Written in C89 so the same files build with the Hitachi SHC compiler
 * (Katana) and with a desktop gcc for testing. No dynamic allocation:
 * the whole machine lives in one VmuState (about 140 KB).
 *
 * The Sega BIOS is NOT needed. When no ROM image is supplied, calls a
 * program makes into the BIOS (flash read/write/verify, clock tick,
 * sleep, exit) are handled by C stand-ins in vmu_hle.c.
 */
#ifndef VMUE_H
#define VMUE_H

typedef unsigned char  vmue_u8;
typedef signed char    vmue_s8;
typedef unsigned short vmue_u16;
typedef short          vmue_s16;
typedef unsigned long  vmue_u32;
typedef long           vmue_s32;

#define VMUE_ROM_SIZE      0x10000
#define VMUE_FLASH_SIZE    0x20000
#define VMUE_LCD_W         48
#define VMUE_LCD_H         32
#define VMUE_LCD_BYTES     (VMUE_LCD_W * VMUE_LCD_H / 8)   /* 192, 6 bytes per row, MSB = leftmost */
#define VMUE_QUARTZ_HZ     32768L

/* Instruction banks */
#define VMUE_BANK_ROM      0
#define VMUE_BANK_FLASH0   1
#define VMUE_BANK_FLASH1   2

/* Buttons for vmue_set_buttons(): set bit = pressed */
#define VMUE_BTN_UP        0x01
#define VMUE_BTN_DOWN      0x02
#define VMUE_BTN_LEFT      0x04
#define VMUE_BTN_RIGHT     0x08
#define VMUE_BTN_A         0x10
#define VMUE_BTN_B         0x20
#define VMUE_BTN_MODE      0x40
#define VMUE_BTN_SLEEP     0x80

/* vmue_state.status */
#define VMUE_RUNNING       0
#define VMUE_EXITED        1   /* program called EXIT_EX (MODE button) */
#define VMUE_BAD_BIOS_CALL 2   /* jumped to a ROM address we do not emulate */

/* Icons in XRAM bank 2 (vmue_get_icons) */
#define VMUE_ICON_FILE     0x40
#define VMUE_ICON_GAME     0x10
#define VMUE_ICON_CLOCK    0x04
#define VMUE_ICON_FLASH    0x01

/* Audio ring buffer (signed 16-bit mono) */
#define VMUE_AUDIO_RING    4096   /* power of two */

typedef struct vmue_state
{
    /* --- memory --- */
    const vmue_u8 *rom;              /* optional 64 KB BIOS image, NULL = built-in stand-ins */
    vmue_u8  flash[VMUE_FLASH_SIZE];
    vmue_u8  ram[2][0x100];          /* main RAM banks 0 (system) and 1 (application) */
    vmue_u8  sfr[0x80];              /* 0x100-0x17F */
    vmue_u8  xram[3][0x80];          /* 0x180-0x1FF, banks 0-2 (bank 2 = icons, 6 bytes used) */
    vmue_u8  wram[0x200];            /* Maple work RAM, reached through VTRBF */
    vmue_u8  t1lr, t1hr;             /* timer 1 reload values (share addresses with T1L/T1H) */

    /* --- CPU --- */
    vmue_u16 pc;
    vmue_u8  bank;                   /* VMUE_BANK_* actually fetched from (switches on JMPF) */
    vmue_u8  int_not_ready;          /* skip interrupt acceptance after RETI / IE / IP / PCON writes */
    vmue_u8  int_count;              /* interrupts being serviced (max 1) */
    vmue_u8  flash_seq;              /* STF unlock sequence */

    /* --- timers --- */
    vmue_u16 base_timer;             /* 14-bit */
    vmue_u8  t0_scale;               /* T0 prescaler */
    vmue_u32 osc_phase;              /* sub-quartz-tick time accumulator */
    vmue_s32 overrun;                /* quartz ticks run past the last vmue_run() request */
    vmue_u32 total_ticks;            /* quartz ticks since reset (wraps) */

    /* --- audio --- */
    vmue_u8  audio_compare;
    vmue_s32 audio_sum;
    vmue_s32 audio_count;
    vmue_u32 audio_phase;
    vmue_u32 audio_rate;             /* output sample rate, 0 = audio off */
    vmue_s16 audio_volume;           /* peak amplitude */
    vmue_s32 audio_x1, audio_y1;     /* DC blocker (a piezo cannot hold a level) */
    vmue_s16 audio_ring[VMUE_AUDIO_RING];
    vmue_u32 audio_head, audio_tail;

    /* --- BIOS stand-ins --- */
    vmue_u8  hle_sleep_phase;
    vmue_u8  buttons;                /* host button state, VMUE_BTN_* */
    vmue_u8  status;                 /* VMUE_RUNNING / VMUE_EXITED / VMUE_BAD_BIOS_CALL */
    vmue_u16 bad_call_pc;
    vmue_u32 flash_writes;           /* flash bytes written since the game was loaded (saves) */
    vmue_u8  bios_menu;              /* started with vmue_boot_bios(): EXIT_EX goes back to the BIOS menu */
} vmue_state;

/* Lifecycle */
void    vmue_init(vmue_state *vmu, const vmue_u8 *rom_or_null);
void    vmue_reset(vmue_state *vmu);

/* Load a game VMS (raw file contents) into flash at block 0 and prepare it to
 * start as the BIOS would. Returns 0 on success, -1 if the file is too big. */
int     vmue_load_game(vmue_state *vmu, const vmue_u8 *vms, vmue_u32 size);

/* Format the flash as an empty VMU (the BIOS' own layout: root block 255,
 * FAT 254, 13 directory blocks 253..241, 200 user blocks), dated as given. */
void    vmue_format_flash(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second);

/* Start the official BIOS from reset, as a real VMU (date setting, then its
 * menu: file manager, Game, clock), with the flash as it is. A game ended
 * with EXIT_EX then goes back to the BIOS menu instead of stopping.
 * Returns -1 without a BIOS image (vmue_init). */
int     vmue_boot_bios(vmue_state *vmu);

/* Set the clock the program sees (binary, like the BIOS keeps it). */
void    vmue_set_date(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second);

/* Run for the given number of 32768 Hz quartz ticks (546 or 547 per 60 Hz frame). */
void    vmue_run(vmue_state *vmu, vmue_u32 quartz_ticks);

/* Execute one instruction (or one halt cycle). Returns quartz ticks elapsed (often 0). */
vmue_u32 vmue_step(vmue_state *vmu);

/* Input: VMUE_BTN_* mask of pressed buttons. */
void    vmue_set_buttons(vmue_state *vmu, vmue_u8 pressed);

/* Output: 48x32, 1 bit per pixel, 6 bytes per row, MSB is the leftmost pixel. All
 * zero when the program has turned the LCD off. */
void    vmue_get_lcd(const vmue_state *vmu, vmue_u8 out[VMUE_LCD_BYTES]);
vmue_u8  vmue_get_icons(const vmue_state *vmu);

/* Audio: choose a sample rate (0 disables), then drain samples each frame. */
void    vmue_audio_config(vmue_state *vmu, vmue_u32 sample_rate, vmue_s16 volume);
vmue_u32 vmue_audio_read(vmue_state *vmu, vmue_s16 *out, vmue_u32 max_samples);

/* Current CPU clock in Hz (5461 quartz, ~145 kHz RC, 1 MHz CF). */
vmue_u32 vmue_cpu_hz(const vmue_state *vmu);

/* DCI files (Nexus card dumps, vmu_dci.c): the directory entry + the file
   with each 4-byte group reversed. vmue_dci_decode() writes the VMS bytes
   (blocks x 512) to vms; returns 0, or -1 if it is not a DCI file or does
   not fit vms_max. */
typedef struct
{
    vmue_u8  type;                  /* $CC game, $33 data */
    vmue_u8  copy_protect;          /* $FF = copy protected */
    char     name[13];              /* VMU file name */
    vmue_u16 blocks;
    vmue_u16 header_block;          /* where the VMS header is (1 for games) */
} vmue_dci_info;

int     vmue_is_dci(const vmue_u8 *data, vmue_u32 size);
int     vmue_dci_decode(const vmue_u8 *dci, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                        vmue_u32 *vms_size, vmue_dci_info *info);

/* .VMU files (a whole VMU's flash, 128 KB, vmu_image.c): copies the game it
   holds to vms (its blocks, following the FAT) and fills info from its
   directory entry. Returns 0, -1 if it is not a formatted 128 KB image (or
   does not fit vms_max), -2 if the VMU holds no game. */
int     vmue_vmu_extract_game(const vmue_u8 *img, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                              vmue_u32 *vms_size, vmue_dci_info *info);

/* Internal helpers shared with vmu_hle.c */
vmue_u8  vmue_mem_read(vmue_state *vmu, vmue_u16 addr);
void    vmue_mem_write(vmue_state *vmu, vmue_u16 addr, vmue_u8 value);
vmue_u32 vmue_hle_call(vmue_state *vmu);

#ifdef VMUE_TRACE
/* Debug builds only (-DVMUE_TRACE): the host provides these. */
void    vmue_trace_mem(vmue_state *vmu, vmue_u16 addr, vmue_u8 value, int is_write);
void    vmue_trace_exec(vmue_state *vmu, vmue_u16 pc, vmue_u8 b0, vmue_u8 b1, vmue_u8 b2);
#endif           /* returns CPU cycles consumed */
void    vmue_hle_clock_tick(vmue_state *vmu);

/* SFR offsets (address - 0x100) */
#define SFR_ACC    0x00
#define SFR_PSW    0x01
#define SFR_B      0x02
#define SFR_C      0x03
#define SFR_TRL    0x04
#define SFR_TRH    0x05
#define SFR_SP     0x06
#define SFR_PCON   0x07
#define SFR_IE     0x08
#define SFR_IP     0x09
#define SFR_EXT    0x0D
#define SFR_OCR    0x0E
#define SFR_T0CNT  0x10
#define SFR_T0PRR  0x11
#define SFR_T0L    0x12
#define SFR_T0LR   0x13
#define SFR_T0H    0x14
#define SFR_T0HR   0x15
#define SFR_T1CNT  0x18
#define SFR_T1LC   0x1A
#define SFR_T1L    0x1B
#define SFR_T1HC   0x1C
#define SFR_T1H    0x1D
#define SFR_MCR    0x20
#define SFR_STAD   0x22
#define SFR_CNR    0x23
#define SFR_TDR    0x24
#define SFR_XBNK   0x25
#define SFR_VCCR   0x27
#define SFR_SCON0  0x30
#define SFR_SBUF0  0x31
#define SFR_SBR    0x32
#define SFR_SCON1  0x34
#define SFR_SBUF1  0x35
#define SFR_P1     0x44
#define SFR_P1DDR  0x45
#define SFR_P1FCR  0x46
#define SFR_P3     0x4C
#define SFR_P3DDR  0x4D
#define SFR_P3INT  0x4E
#define SFR_FPR    0x54
#define SFR_P7     0x5C
#define SFR_I01CR  0x5D
#define SFR_I23CR  0x5E
#define SFR_ISL    0x5F
#define SFR_VSEL   0x63
#define SFR_VRMAD1 0x64
#define SFR_VRMAD2 0x65
#define SFR_VTRBF  0x66
#define SFR_BTCR   0x7F

#endif
