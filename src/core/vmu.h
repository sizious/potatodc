/*
 * vmu.h - Sega VMU (LC86K87) emulator core.
 *
 * C port of the DreamPotato core (C) 2025 Rikki Gibson, MIT License.
 * See LICENSE in the project root.
 *
 * Written in C89 so that the same codebase compiles with the Hitachi SHC
 * compiler (Katana) as well as desktop GCC for testing. Features zero dynamic
 * allocation: the entire emulator state resides in a single vmue_state structure
 * (approximately 140 KB).
 *
 * An official Sega BIOS is NOT required. When no ROM dump is supplied, BIOS
 * service calls made by a program (flash read/write/verify, clock updates,
 * sleep, exit) are handled by native C high-level emulation (HLE) routines in vmu_hle.c.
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

/* VMU file system in flash (the layout the BIOS formats, see vmue_format_flash):
     blocks   0..199  files (a game from block 0, data files from the top down)
            200..240  hidden area
            241..253  directory (13 blocks, used from 253 down)
                 254  FAT
                 255  root block */
#define VMUE_BLOCK_SIZE    512
#define VMUE_BLOCKS        256
#define VMUE_USER_BLOCKS   200
#define VMUE_DIR_LAST      253
#define VMUE_DIR_BLOCKS    13
#define VMUE_FAT_BLOCK     254
#define VMUE_ROOT_BLOCK    255
#define VMUE_GAME_BLOCKS   128      /* a game: blocks 0..127 at most */
#define VMUE_GAME_AREA     (VMUE_GAME_BLOCKS * VMUE_BLOCK_SIZE)  /* where a game lives, and what it may write */
#define VMUE_GAME_HEADER   0x200    /* a game's VMS header: block 1, after the interrupt vectors */
#define VMUE_HEADER_SIZE   0x80     /* VMS header (names, icon count, ...), before the icons */

/* Root block fields (16-bit values little-endian) */
#define VMUE_FORMATTED          0x55    /* 16 times at the start when formatted */
#define VMUE_FORMATTED_LEN      16
#define VMUE_ROOT_COLOR         0x10    /* 1 = custom colour, then B G R A */
#define VMUE_ROOT_DATE          0x30    /* BCD: century, year, month, day, hour, minute, second, weekday */
#define VMUE_ROOT_LAST_BLOCK    0x40
#define VMUE_ROOT_PARTITION     0x42
#define VMUE_ROOT_SELF          0x44    /* the root block's own number */
#define VMUE_ROOT_FAT           0x46    /* FAT: block, size in blocks */
#define VMUE_ROOT_FAT_SIZE      0x48
#define VMUE_ROOT_DIR           0x4A    /* directory: last block, size in blocks */
#define VMUE_ROOT_DIR_SIZE      0x4C
#define VMUE_ROOT_ICON          0x4E
#define VMUE_ROOT_SORT          0x4F
#define VMUE_ROOT_HIDDEN        0x50    /* hidden area: first block, size in blocks */
#define VMUE_ROOT_HIDDEN_SIZE   0x52
#define VMUE_ROOT_GAME          0x54    /* game area: first block, size in blocks */
#define VMUE_ROOT_GAME_SIZE     0x56

/* FAT: one 16-bit entry per block, the next block of the file, or: */
#define VMUE_FAT_END            0xFFFA  /* last block of a file (or a one-block system area) */
#define VMUE_FAT_FREE           0xFFFC

/* Directory entries (also the 32-byte header of a DCI file) */
#define VMUE_DIRENT_SIZE        32
#define VMUE_DIRENT_TYPE        0x00    /* VMUE_FILE_*, 0 = unused */
#define VMUE_DIRENT_COPY        0x01    /* VMUE_COPY_PROTECTED, or 0 */
#define VMUE_DIRENT_FIRST       0x02    /* first block */
#define VMUE_DIRENT_NAME        0x04    /* VMUE_NAME_LEN characters, space-padded */
#define VMUE_DIRENT_DATE        0x10    /* 8 BCD bytes, as VMUE_ROOT_DATE */
#define VMUE_DIRENT_BLOCKS      0x18    /* size in blocks */
#define VMUE_DIRENT_HEADER      0x1A    /* block of the VMS header (1 for a game) */
#define VMUE_NAME_LEN           12
#define VMUE_FILE_DATA          0x33
#define VMUE_FILE_GAME          0xCC
#define VMUE_COPY_PROTECTED     0xFF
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

/* Data memory: 9-bit addresses */
#define VMUE_RAM_SIZE      0x100  /* $000-$0FF: RAM, the bank PSW.RAMBK0 selects */
#define VMUE_SFR_BASE      0x100  /* $100-$17F: special function registers (SFR_*) */
#define VMUE_SFR_COUNT     0x80
#define VMUE_XRAM_BASE     0x180  /* $180-$1FF: XRAM (LCD, icons), the bank XBNK selects */
#define VMUE_XRAM_SIZE     0x80
#define VMUE_DATA_MASK     0x1FF

/* BIOS services: the ROM addresses a program calls (Sega's names, see vmu_hle.c) */
#define VMUE_BIOS_FM_WRT_EX   0x100   /* write 128 bytes of RAM $80-$FF to flash */
#define VMUE_BIOS_FM_WRTA_EX  0x108   /* same */
#define VMUE_BIOS_FM_VRF_EX   0x110   /* compare flash with RAM $80-$FF */
#define VMUE_BIOS_FM_PRD_EX   0x120   /* read flash into RAM $80-$FF */
#define VMUE_BIOS_TIMER_EX    0x130   /* base timer interrupt: clock */
#define VMUE_BIOS_SLEEP_EX    0x140   /* LCD off until SLEEP */
#define VMUE_BIOS_EXIT_EX     0x1F0   /* leave the program (MODE) */

typedef struct vmue_state
{
    /* --- memory --- */
    const vmue_u8 *rom;              /* optional 64 KB BIOS image, NULL = built-in stand-ins */
    vmue_u8  flash[VMUE_FLASH_SIZE];
    vmue_u8  ram[2][VMUE_RAM_SIZE];  /* main RAM banks 0 (system) and 1 (application) */
    vmue_u8  sfr[VMUE_SFR_COUNT];    /* VMUE_SFR_BASE: $100-$17F */
    vmue_u8  xram[3][VMUE_XRAM_SIZE];/* VMUE_XRAM_BASE: $180-$1FF, banks 0-2 (bank 2 = icons, 6 bytes used) */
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

/* Load a game VMS (raw file contents) into flash starting at block 0 and initialize
 * boot state matching official BIOS launch behavior. Returns 0 on success, or -1 if
 * the file exceeds available capacity. */
int     vmue_load_game(vmue_state *vmu, const vmue_u8 *vms, vmue_u32 size);

/* Format flash memory as an empty VMU matching official BIOS structure: root block 255,
 * FAT block 254, 13 directory blocks 253..241, and 200 user blocks, initialized to the given date. */
void    vmue_format_flash(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second);

/* Boot the official BIOS from reset, simulating a physical VMU (clock setup, followed by
 * main system menu: file manager, Game mode, clock), using the current flash contents.
 * Games exiting via EXIT_EX return to the BIOS menu rather than stopping the emulator.
 * Returns -1 if no BIOS image was provided to vmue_init. */
int     vmue_boot_bios(vmue_state *vmu);

/* Set the system clock exposed to the running program (binary format matching BIOS storage). */
void    vmue_set_date(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second);

/* Run emulation for the given number of 32,768 Hz quartz ticks (546 or 547 ticks per 60 Hz frame). */
void    vmue_run(vmue_state *vmu, vmue_u32 quartz_ticks);

/* Execute one instruction (or one halt cycle). Returns quartz ticks consumed (frequently 0). */
vmue_u32 vmue_step(vmue_state *vmu);

/* Input: bitmask of currently pressed buttons (VMUE_BTN_*). */
void    vmue_set_buttons(vmue_state *vmu, vmue_u8 pressed);

/* Output: 48x32 framebuffer, 1 bit per pixel, 6 bytes per row, MSB is the leftmost pixel.
 * Cleared to all zeros when the running program powers down the LCD. */
void    vmue_get_lcd(const vmue_state *vmu, vmue_u8 out[VMUE_LCD_BYTES]);
vmue_u8  vmue_get_icons(const vmue_state *vmu);

/* Audio: configure output sample rate (0 disables sound), then read synthesized PCM samples per frame. */
void    vmue_audio_config(vmue_state *vmu, vmue_u32 sample_rate, vmue_s16 volume);
vmue_u32 vmue_audio_read(vmue_state *vmu, vmue_s16 *out, vmue_u32 max_samples);

/* Current CPU clock in Hz (5,461 Hz on quartz, ~145 kHz on RC, 1 MHz on CF oscillator). */
vmue_u32 vmue_cpu_hz(const vmue_state *vmu);

/* DCI files (Nexus card dumps, vmu_dci.c): directory entry header followed by file
   blocks with the bytes of each 4-byte group reversed. vmue_dci_decode() converts this to standard
   VMS data (blocks * 512 bytes) in vms; returns 0 on success, or -1 if the file is
   not a valid DCI image or exceeds vms_max. */
typedef struct
{
    vmue_u8  type;                  /* $CC game, $33 data */
    vmue_u8  copy_protect;          /* $FF = copy protected */
    char     name[13];              /* VMU filename */
    vmue_u16 blocks;
    vmue_u16 header_block;          /* location of the VMS header (1 for games) */
} vmue_dci_info;

int     vmue_is_dci(const vmue_u8 *data, vmue_u32 size);
int     vmue_dci_decode(const vmue_u8 *dci, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                        vmue_u32 *vms_size, vmue_dci_info *info);

/* .VMU files (complete 128 KB VMU flash images, vmu_image.c): extracts the contained game
   executable into vms (traversing the FAT chain) and populates info from its directory entry.
   Returns 0 on success, -1 if the image is not a formatted 128 KB dump (or exceeds vms_max),
   or -2 if the dump contains no executable game. */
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

/* SFR offsets (address - VMUE_SFR_BASE) */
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
