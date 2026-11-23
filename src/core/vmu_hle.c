/*
 * vmu_hle.c - High-level emulation (HLE) routines for VMU BIOS service calls.
 *
 * A program invokes the BIOS using "not1 ext,0 / jmpf $01x0" through its local
 * copy of the vector jump table in flash. The BIOS performs the requested action,
 * restores EXT.0, and jumps to the return address following the jmpf (typically a RET).
 * The routines below reproduce this functionality natively in C, implemented from
 * documented specifications (Sega VMU documentation, Marcus Comstedt's technical notes,
 * and the annotated disassembly in gyrovorbis/vmu-bios-disassembly). No proprietary BIOS
 * code is included.
 *
 *  $0100 FM_WRT_EX   Write 128 bytes from RAM $80-$FF to flash
 *  $0108 FM_WRTA_EX  Same as above
 *  $0110 FM_VRF_EX   Verify flash against RAM $80-$FF
 *  $0120 FM_PRD_EX   Read flash into RAM $80-$FF
 *  $0130 TIMER_EX    Base timer interrupt service: calendar / clock update
 *  $0140 SLEEP_EX    Power down LCD until SLEEP button event
 *  $01F0 EXIT_EX     Terminate program execution (MODE button)
 *
 * Parameters are passed via the current RAM bank (bank 1 for user programs):
 * $7D flash bank, $7E high address byte, $7F low address byte.
 */
#include "vmu.h"

/* (the flash services' parameters and buffer, VMUE_FM_*, and the BIOS
   variables in RAM bank 0, V_*, are in vmu.h) */
#define FM_PTR   0x00   /* where the BIOS leaves its buffer pointer */

/* Rough cycle costs, so the program does not see the calls as instant. */
#define CYC_WRITE   2000
#define CYC_READ    1300
#define CYC_VERIFY  1300
#define CYC_TIMER   60

/* Where each service goes back to the program: the instruction after the
   jmpf in the program's own copy of the call table in flash (the BIOS's
   "not1 ext,0 / jmpf" return, as in the disassembly) */
#define RET_FM_WRT_EX   0x105
#define RET_FM_WRTA_EX  0x10B
#define RET_FM_VRF_EX   0x115
#define RET_FM_PRD_EX   0x125
#define RET_TIMER_EX    0x139
#define RET_SLEEP_EX    0x145

static void return_to_flash(vmue_state *vmu, vmue_u16 resume)
{
    vmu->sfr[SFR_EXT] ^= EXT_FLASH0;                /* not1 ext,0 */
    if (vmu->sfr[SFR_EXT] & EXT_FLASH0)    vmu->bank = VMUE_BANK_FLASH0;
    else if (vmu->sfr[SFR_EXT] & EXT_ROM)  vmu->bank = VMUE_BANK_ROM;
    else                                vmu->bank = VMUE_BANK_FLASH1;
    vmu->pc = resume;                               /* jmpf resume */
}

static vmue_u32 flash_addr(vmue_u8 bank, vmue_u8 hi, vmue_u8 lo)
{
    return ((vmue_u32)(bank & 1) << 16) | ((vmue_u32)hi << 8) | lo;
}

/* The flash access icon, as EnableFlashIcon/DisableFlashIcon leave it:
   XBNK = the icon bank and its flash icon byte ($184) cleared once the call is over. */
static void flash_icon_off(vmue_state *vmu)
{
    vmu->sfr[SFR_XBNK] = XBNK_ICONS;
    vmu->xram[XBNK_ICONS][XICON_FLASH] = 0x00;
}

/*
 * FM_WRT_EX (FmWrtExGuard + FlashWritePage): a game may only write within its own
 * allocated flash space. The call is rejected (ACC = $FF, no flash write) unless
 * FmBank == 0 and FmAddrHi <= 2 * GameLastBlock + 1; the BIOS also rejects
 * GameLastBlock == 0 (single-block game) and >= 128. FmAddrLo is aligned to a 128-byte page boundary.
 */
static void fm_write(vmue_state *vmu)
{
    vmue_u8 bank = vmue_mem_read(vmu, VMUE_FM_BANK);
    vmue_u8 hi = vmue_mem_read(vmu, VMUE_FM_HI);
    vmue_u8 lo, last = 0;
    vmue_u8 glb = vmu->ram[0][V_GAME_LAST_BLK];
    int i;

    if (bank != 0 || glb == 0 || glb >= VMUE_GAME_BLOCKS || hi > (vmue_u8)(2 * glb + 1))
    {
        flash_icon_off(vmu);
        vmu->sfr[SFR_ACC] = VMUE_FM_ERROR;
        return;
    }
    lo = (vmue_u8)(vmue_mem_read(vmu, VMUE_FM_LO) & ~(VMUE_FM_PAGE - 1));   /* the page's start */
    vmue_mem_write(vmu, VMUE_FM_LO, lo);
    for (i = 0; i < VMUE_FM_PAGE; i++)
    {
        last = vmue_mem_read(vmu, (vmue_u16)(VMUE_FM_BUF + i));
        vmu->flash[flash_addr(0, hi, (vmue_u8)(lo + i))] = last;
        vmu->flash_writes++;
    }
    /* registers as FlashProgramPage leaves them */
    vmu->sfr[SFR_FPR] = 0x00;
    vmu->sfr[SFR_TRH] = hi;
    vmu->sfr[SFR_TRL] = (vmue_u8)(lo | (VMUE_FM_PAGE - 1));   /* the page's last byte */
    vmu->sfr[SFR_B] = last;
    vmue_mem_write(vmu, FM_PTR, 0x00);
    flash_icon_off(vmu);
    vmu->sfr[SFR_ACC] = VMUE_FM_OK;
}

static void fm_read(vmue_state *vmu)
{
    vmue_u8 bank = vmue_mem_read(vmu, VMUE_FM_BANK);
    vmue_u8 hi = vmue_mem_read(vmu, VMUE_FM_HI);
    vmue_u8 lo = vmue_mem_read(vmu, VMUE_FM_LO);
    vmue_u8 dst = VMUE_FM_BUF;

    vmu->sfr[SFR_FPR] = bank;                       /* st fpr: the whole byte */
    vmu->sfr[SFR_TRH] = hi;
    /* FlashReadPage: "inc $00 / ld $00 / inc trl / bz" - BZ tests ACC, which
       holds the buffer pointer, so it always copies 128 bytes ($80-$FF).
       TRL just counts on (wrapping inside the 256-byte page, TRH unchanged). */
    do
    {
        vmue_mem_write(vmu, dst, vmu->flash[flash_addr(bank, hi, lo)]);
        dst++;
        lo++;
    } while (dst != 0);
    vmu->sfr[SFR_TRL] = lo;                         /* start + $80 */
    vmue_mem_write(vmu, FM_PTR, 0x00);              /* the BIOS uses $00 as its pointer */
    vmu->sfr[SFR_ACC] = VMUE_FM_OK;
}

static void fm_verify(vmue_state *vmu)
{
    vmue_u8 bank = vmue_mem_read(vmu, VMUE_FM_BANK);
    vmue_u8 hi = vmue_mem_read(vmu, VMUE_FM_HI);
    vmue_u8 lo = vmue_mem_read(vmu, VMUE_FM_LO);
    vmue_u8 ptr = VMUE_FM_BUF;
    vmue_u8 diff;

    vmu->sfr[SFR_FPR] = bank;                       /* st fpr: the whole byte */
    vmu->sfr[SFR_TRH] = hi;
    for (;;)
    {
        diff = (vmue_u8)(vmu->flash[flash_addr(bank, hi, lo)] ^ vmue_mem_read(vmu, ptr));
        if (diff)
            break;
        lo++;
        if ((lo & (VMUE_FM_PAGE - 1)) == 0)
            lo ^= VMUE_FM_PAGE;                          /* stay inside the 128-byte page */
        ptr++;
        diff = ptr;                                 /* ACC = pointer, 0 once all 128 matched */
        if (ptr == 0)
            break;
    }
    vmu->sfr[SFR_TRL] = lo;
    vmue_mem_write(vmu, FM_PTR, ptr);
    vmu->sfr[SFR_ACC] = diff;
}

static int days_in_month(int month, int leap)
{
    static const vmue_u8 days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month == 2 && leap)
        return 29;
    if (month < 1 || month > 12)
        return 31;
    return days[month - 1];
}

/* Half-second clock tick: the binary date in RAM bank 0 (V_YEAR_HI..V_LEAP_YEAR). */
void vmue_hle_clock_tick(vmue_state *vmu)
{
    vmue_u8 *r = vmu->ram[0];
    int year;

    if (r[V_HALF_SECOND] == 0)
    {
        r[V_HALF_SECOND] = 1;
        return;
    }
    r[V_HALF_SECOND] = 0;
    if (++r[V_SECOND] < 60) return;
    r[V_SECOND] = 0;
    if (++r[V_MINUTE] < 60) return;
    r[V_MINUTE] = 0;
    if (++r[V_HOUR] < 24) return;
    r[V_HOUR] = 0;
    if (++r[V_DAY] <= days_in_month(r[V_MONTH], r[V_LEAP_YEAR])) return;
    r[V_DAY] = 1;
    if (++r[V_MONTH] <= 12) return;
    r[V_MONTH] = 1;
    year = ((r[V_YEAR_HI] << 8) | r[V_YEAR_LO]) + 1;
    r[V_YEAR_HI] = (vmue_u8)(year >> 8);
    r[V_YEAR_LO] = (vmue_u8)year;
    r[V_LEAP_YEAR] = (vmue_u8)((year % 4 == 0 && year % 100 != 0) || year % 400 == 0);
    r[V_YEAR_DIV4_HI] = (vmue_u8)((year / 4) >> 8);       /* UpdateLeapYear */
    r[V_YEAR_DIV4_LO] = (vmue_u8)(year / 4);
}

/*
 * BaseTimerIsr, called by TIMER_EX: Interrupt 1 increments FastTicks (active only
 * when FastTickDisabled is 0; otherwise the pending interrupt flag is retained).
 * Interrupt 0 (executing every half-second) updates the real-time clock, clears
 * held button states once all buttons are released, checks battery status (Port 7.1;
 * our implementation always reports nominal battery), and increments IdleTicks and
 * HalfSecTicks. Registers ACC, B, C, and the caller's PSW are preserved.
 */
static void base_timer_service(vmue_state *vmu)
{
    vmue_u8 *r = vmu->ram[0];
    if (r[V_FAST_TICK_OFF] == 0 && (vmu->sfr[SFR_BTCR] & BTCR_INT1_FLAG))
    {
        vmu->sfr[SFR_BTCR] &= (vmue_u8)~BTCR_INT1_FLAG;
        r[V_FAST_TICKS]++;
    }
    if (vmu->sfr[SFR_BTCR] & BTCR_INT0_FLAG)
    {
        vmu->sfr[SFR_BTCR] &= (vmue_u8)~BTCR_INT0_FLAG;
        vmue_hle_clock_tick(vmu);
        if (vmu->sfr[SFR_P3] == P3_NONE)
        {
            r[V_BUTTONS_LAST] = r[V_BUTTONS_CUR];
            r[V_BUTTONS_CUR] = 0;
        }
        r[V_IDLE_TICKS]++;
        r[V_HALFSEC_TICKS]++;
    }
}

static vmue_u32 sleep_step(vmue_state *vmu)
{
    /* While "asleep" the BIOS's own interrupt handlers would run; do their work. */
    if (vmu->sfr[SFR_BTCR] & (BTCR_INT0_FLAG | BTCR_INT1_FLAG))
        base_timer_service(vmu);
    vmu->sfr[SFR_P3INT] &= (vmue_u8)~P3INT_FLAG;

    switch (vmu->hle_sleep_phase)
    {
    case 0:
        vmue_mem_write(vmu, VMUE_SFR_BASE + SFR_VCCR, 0x00);          /* LCD off */
        vmue_mem_write(vmu, VMUE_SFR_BASE + SFR_MCR, 0x00);
        vmu->hle_sleep_phase = 1;
        break;
        /* (BatteryCheck and BiosMode are saved and restored by the BIOS:
           nothing to do, the stand-in never changes them) */
    case 1:                                         /* wait until every button is released */
        if (vmu->buttons == 0)
        {
            vmu->sfr[SFR_P3INT] |= P3INT_IE;        /* set1 p3int,0: buttons wake the HALT */
            vmu->hle_sleep_phase = 2;
        }
        break;
    default:                                        /* wait for SLEEP */
        if (vmu->buttons & VMUE_BTN_SLEEP)
        {
            vmue_mem_write(vmu, VMUE_SFR_BASE + SFR_MCR, 0x09);
            vmue_mem_write(vmu, VMUE_SFR_BASE + SFR_VCCR, VCCR_LCD_ON);
            vmu->ram[0][V_SLEEP_CTL] = 0x00;
            vmu->ram[0][V_IDLE_TICKS] = 0x01;
            vmu->hle_sleep_phase = 0;
            return_to_flash(vmu, RET_SLEEP_EX);
        }
        break;
    }
    return 64;
}

vmue_u32 vmue_hle_call(vmue_state *vmu)
{
    switch (vmu->pc)
    {
    case VMUE_BIOS_FM_WRT_EX:
        fm_write(vmu);
        return_to_flash(vmu, RET_FM_WRT_EX);
        return CYC_WRITE;
    case VMUE_BIOS_FM_WRTA_EX:
        fm_write(vmu);
        return_to_flash(vmu, RET_FM_WRTA_EX);
        return CYC_WRITE;
    case VMUE_BIOS_FM_VRF_EX:
        fm_verify(vmu);
        return_to_flash(vmu, RET_FM_VRF_EX);
        return CYC_VERIFY;
    case VMUE_BIOS_FM_PRD_EX:
        fm_read(vmu);
        return_to_flash(vmu, RET_FM_PRD_EX);
        return CYC_READ;
    case VMUE_BIOS_TIMER_EX:
        {
            vmue_u8 psw = vmu->sfr[SFR_PSW];         /* the BIOS preserves the caller's PSW */
            base_timer_service(vmu);
            vmu->sfr[SFR_PSW] = psw;
        }
        return_to_flash(vmu, RET_TIMER_EX);
        return CYC_TIMER;
    case VMUE_BIOS_SLEEP_EX:
        return sleep_step(vmu);
    case VMUE_BIOS_EXIT_EX:
        vmu->status = VMUE_EXITED;
        return 1;
    default:
        vmu->status = VMUE_BAD_BIOS_CALL;
        vmu->bad_call_pc = vmu->pc;
        return 1;
    }
}
