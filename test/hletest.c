/*
 * hletest.c - Validates BIOS HLE routines against documented hardware behavior
 * in gyrovorbis/vmu-bios-disassembly (FmWrtExGuard, FlashReadPage, etc.).
 *
 *   make test   (compiles build/test/hletest.exe and runs all checks)
 */
#include <stdio.h>
#include <string.h>
#include "../src/core/vmu.h"

static vmue_state vmu;
static int fails;

#define TEST_PC  0x1000          /* where step1() puts its instruction, in flash */

#define CHECK(cond, what) do { if (!(cond)) { printf("FAIL: %s\n", what); fails++; } else printf("ok:   %s\n", what); } while (0)

/* Call a BIOS entry the way a program does: from bank 1 RAM, EXT.0 flipped to ROM. */
static void call(vmue_u16 entry, vmue_u8 bank, vmue_u8 hi, vmue_u8 lo)
{
    vmue_mem_write(&vmu, VMUE_FM_BANK, bank);
    vmue_mem_write(&vmu, VMUE_FM_HI, hi);
    vmue_mem_write(&vmu, VMUE_FM_LO, lo);
    vmu.sfr[SFR_EXT] ^= EXT_FLASH0;
    vmu.bank = VMUE_BANK_ROM;
    vmu.pc = entry;
    vmue_hle_call(&vmu);
}

static void load(int blocks)
{
    static vmue_u8 vms[VMUE_GAME_AREA];
    memset(vms, 0x11, sizeof vms);
    vmue_init(&vmu, NULL);
    vmue_load_game(&vmu, vms, (vmue_u32)blocks * VMUE_BLOCK_SIZE);
}

/* Run one 2-byte instruction from flash TEST_PC (interrupts off) */
static void step1(vmue_u8 b0, vmue_u8 b1)
{
    vmu.flash[TEST_PC] = b0;
    vmu.flash[TEST_PC + 1] = b1;
    vmu.sfr[SFR_IE] = 0;
    vmu.bank = VMUE_BANK_FLASH0;
    vmu.pc = TEST_PC;
    vmue_step(&vmu);
}

/* A fresh VMU with ACC and PSW set, then one instruction */
static void run1(vmue_u8 b0, vmue_u8 b1, vmue_u8 acc, vmue_u8 psw)
{
    load(10);
    vmu.sfr[SFR_ACC] = acc;
    vmu.sfr[SFR_PSW] = psw;
    step1(b0, b1);
}

int main(void)
{
    int i;

    /* 10-block game: pages 0..19 are its own (FmAddrHi <= 2*9+1 = 19) */
    load(10);
    for (i = 0; i < VMUE_FM_PAGE; i++) vmue_mem_write(&vmu, (vmue_u16)(VMUE_FM_BUF + i), (vmue_u8)i);
    call(VMUE_BIOS_FM_WRT_EX, 0, 0x13, 0x85);
    CHECK(vmu.sfr[SFR_ACC] == 0x00, "write inside the game (page $13) accepted");
    CHECK(vmu.flash[0x1380] == 0 && vmu.flash[0x13FF] == 127, "address rounded down to $1380");
    CHECK(vmu.flash[0x1300] == 0x11, "the other half page untouched");
    CHECK(vmue_mem_read(&vmu, VMUE_FM_LO) == 0x80, "FmAddrLo rounded in RAM");
    CHECK(vmu.pc == 0x105 && vmu.bank == VMUE_BANK_FLASH0, "returns to flash $0105");
    CHECK(vmu.sfr[SFR_TRL] == 0xFF && vmu.sfr[SFR_TRH] == 0x13, "TRH:TRL on the last byte written");
    CHECK(vmu.sfr[SFR_XBNK] == XBNK_ICONS && vmu.xram[XBNK_ICONS][XICON_FLASH] == 0, "flash icon helper leaves XBNK=2, icon off");

    call(VMUE_BIOS_FM_WRTA_EX, 0, 0x14, 0x00);
    CHECK(vmu.sfr[SFR_ACC] == 0xFF && vmu.flash[0x1400] == 0x00, "write past the game (page $14) refused");
    CHECK(vmu.pc == 0x10B, "FM_WRTA_EX returns to flash $010B");

    call(VMUE_BIOS_FM_WRT_EX, 1, 0x00, 0x00);
    CHECK(vmu.sfr[SFR_ACC] == 0xFF, "write to flash bank 1 refused");

    load(1);
    call(VMUE_BIOS_FM_WRT_EX, 0, 0x00, 0x00);
    CHECK(vmu.sfr[SFR_ACC] == 0xFF, "one-block game: write refused, as the BIOS does");

    /* read: from $x80 copies 128 bytes, ACC/R0 end at $00 */
    load(10);
    vmu.flash[0x1080] = 0xAB; vmu.flash[0x10FF] = 0xCD;
    call(VMUE_BIOS_FM_PRD_EX, 0, 0x10, 0x80);
    CHECK(vmue_mem_read(&vmu, VMUE_FM_BUF) == 0xAB && vmue_mem_read(&vmu, VMUE_FM_BUF + VMUE_FM_PAGE - 1) == 0xCD, "FM_PRD_EX reads 128 bytes");
    CHECK(vmu.sfr[SFR_ACC] == 0x00 && vmu.sfr[SFR_TRL] == 0x00 && vmu.pc == 0x125, "FM_PRD_EX registers and return");
    CHECK(vmu.sfr[SFR_FPR] == 0x00, "FPR = FmBank");

    /* read from a 256-byte boundary: still 128 bytes, RAM below $80 untouched */
    vmu.flash[0x2000] = 0x5A; vmu.flash[0x207F] = 0xA5; vmu.flash[0x2080] = 0x77;
    vmue_mem_write(&vmu, 0x40, 0x99);
    call(VMUE_BIOS_FM_PRD_EX, 0, 0x20, 0x00);
    CHECK(vmue_mem_read(&vmu, VMUE_FM_BUF) == 0x5A && vmue_mem_read(&vmu, VMUE_FM_BUF + VMUE_FM_PAGE - 1) == 0xA5, "FM_PRD_EX from $xx00 reads $xx00-$xx7F");
    CHECK(vmue_mem_read(&vmu, 0x40) == 0x99 && vmue_mem_read(&vmu, VMUE_FM_HI) == 0x20, "RAM $00-$7F (params) not overwritten");
    CHECK(vmu.sfr[SFR_TRL] == 0x80 && vmu.sfr[SFR_ACC] == 0x00, "TRL = start + $80, ACC = 0");

    /* verify: identical -> 0, else the XOR of the first difference */
    call(VMUE_BIOS_FM_PRD_EX, 0, 0x10, 0x80);
    call(VMUE_BIOS_FM_VRF_EX, 0, 0x10, 0x80);
    CHECK(vmu.sfr[SFR_ACC] == 0x00 && vmu.pc == 0x115, "FM_VRF_EX match");
    vmue_mem_write(&vmu, 0x90, (vmue_u8)(vmue_mem_read(&vmu, 0x90) ^ 0x0F));
    call(VMUE_BIOS_FM_VRF_EX, 0, 0x10, 0x80);
    CHECK(vmu.sfr[SFR_ACC] == 0x0F, "FM_VRF_EX mismatch gives the XOR");

    /* TIMER_EX: half-second tick, PSW kept, counters */
    vmue_set_date(&vmu, 1999, 12, 31, 23, 59, 59);
    vmu.ram[0][V_HALF_SECOND] = 1;
    vmu.sfr[SFR_BTCR] |= BTCR_INT0_FLAG;
    {
        vmue_u8 psw = vmu.sfr[SFR_PSW];
        vmue_u8 idle = vmu.ram[0][V_IDLE_TICKS];
        call(VMUE_BIOS_TIMER_EX, 0, 0, 0);
        CHECK(vmu.sfr[SFR_PSW] == psw && vmu.pc == 0x139, "TIMER_EX keeps PSW, returns to $0139");
        CHECK(vmu.ram[0][V_YEAR_LO] == (2000 & 0xFF) && vmu.ram[0][V_MONTH] == 1 && vmu.ram[0][V_DAY] == 1, "new year 2000");
        CHECK(vmu.ram[0][V_LEAP_YEAR] == 1 && vmu.ram[0][V_YEAR_DIV4_LO] == (500 & 0xFF), "2000 is leap, year/4 = 500");
        CHECK(vmu.ram[0][V_IDLE_TICKS] == (vmue_u8)(idle + 1), "IdleTicks counted");
        CHECK((vmu.sfr[SFR_BTCR] & BTCR_INT0_FLAG) == 0, "base timer int0 flag cleared");
    }

    /* CPU edge cases from DreamPotato's tests (#54, #55) */
    {
        /* ADDC #$FF with A = $A7, CY = 1: wraps back to $A7, carry out */
        run1(0x91, 0xFF, 0xA7, 0x80);
        CHECK(vmu.sfr[SFR_ACC] == 0xA7 && (vmu.sfr[SFR_PSW] & (PSW_CY | PSW_AC | PSW_OV)) == (PSW_CY | PSW_AC),
              "ADDC: carry when the result wraps to A (CY, AC set, OV clear)");

        /* SUBC #$FF with A = $A7, CY = 1: same edge, borrow out */
        run1(0xB1, 0xFF, 0xA7, 0x80);
        CHECK(vmu.sfr[SFR_ACC] == 0xA7 && (vmu.sfr[SFR_PSW] & (PSW_CY | PSW_AC | PSW_OV)) == (PSW_CY | PSW_AC),
              "SUBC: borrow when the result wraps to A (CY, AC set, OV clear)");

        /* POP ACC with no PUSH before: reads the stack top, SP goes down */
        load(10);
        vmu.ram[0][0x80] = 0xFF;
        vmu.sfr[SFR_SP] = 0x80;
        vmu.sfr[SFR_ACC] = 0;
        step1(0x71, 0x00);
        CHECK(vmu.sfr[SFR_ACC] == 0xFF && vmu.sfr[SFR_SP] == 0x7F && vmu.pc == TEST_PC + 2,
              "POP without a PUSH: A = stack top, SP - 1, next instruction");
    }

    printf("%s (%d failure%s)\n", fails ? "FAILED" : "all passed", fails, fails == 1 ? "" : "s");
    return fails != 0;
}
