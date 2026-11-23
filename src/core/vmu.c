/*
 * vmu.c - Sanyo LC86K87 CPU core, memory mapping, SFRs, timers, interrupts.
 *
 * C port of DreamPotato.Core (Cpu.cs, Memory.cs, SpecialFunctionRegisters.cs,
 * Interrupts.cs, Display.cs, Audio.cs) (C) 2025 Rikki Gibson, MIT License.
 *
 * Intentional architectural differences from DreamPotato:
 *  - Time is tracked directly in 32,768 Hz quartz ticks using integer phase
 *    accumulators rather than 100 ns .NET ticks (avoiding 64-bit math on SH-4);
 *  - Audio synthesis uses a fixed-point box filter over the T1 pulse rather than floating-point math;
 *  - T0H/T1H in 16-bit mode only trigger overflow handling when actually incremented
 *    (DreamPotato re-triggers when reload value is 0, and T1H keys off sticky T1LOVF);
 *  - Omit serial port emulation, Maple bus, and debugger stubs.
 */
#include "vmu.h"

#define OSC_CF_HZ  6000000L /* the oscillators (OCR) */
#define OSC_RC_HZ  872000L
#define WRAM_MASK  0x1FF    /* VRMAD: 9 bits */
#define BT_MASK    0x3FFF   /* the base timer's counter: 14 bits */

/* Flash programming: the unlock sequence written with STF in FPR_UNLOCK
   mode, then one page of STF writes */
#define FLASH_CMD_ADDR1  0x5555
#define FLASH_CMD_ADDR2  0x2AAA
#define FLASH_CMD1       0xAA
#define FLASH_CMD2       0x55
#define FLASH_CMD_WRITE  0xA0
#define FLASH_PAGE       128

#define NO_INT     0xFFFF
#define SP_START   0x7F     /* the stack: RAM bank 0 from $80 up (PUSH pre-increments) */
#define OPEN_BUS   0xFF     /* read from XRAM nothing is mapped at */

static vmue_u8 g_cycles[256];
static int    g_tables_ready = 0;

/* ------------------------------------------------------------------ */
/* Tables                                                              */
/* ------------------------------------------------------------------ */

static void set_range(int lo, int hi, vmue_u8 c)
{
    int i;
    for (i = lo; i <= hi; i++)
        g_cycles[i] = c;
}

static void build_tables(void)
{
    if (g_tables_ready)
        return;

    /* Default for the ALU / load / store / CLR1 / SET1 / NOT1 groups: 1 cycle */
    set_range(0x00, 0xFF, 1);

    g_cycles[0x01] = 2;                 /* BR */
    set_range(0x08, 0x0F, 2);           /* CALL */
    g_cycles[0x10] = 4;                 /* CALLR */
    g_cycles[0x11] = 4;                 /* BRF */
    set_range(0x18, 0x1F, 2);           /* CALL */
    g_cycles[0x20] = 2;                 /* CALLF */
    g_cycles[0x21] = 2;                 /* JMPF */
    set_range(0x22, 0x23, 2);           /* MOV #i8,d9 */
    set_range(0x28, 0x2F, 2);           /* JMP */
    g_cycles[0x30] = 7;                 /* MUL */
    set_range(0x31, 0x37, 2);           /* BE */
    set_range(0x38, 0x3F, 2);           /* JMP */
    g_cycles[0x40] = 7;                 /* DIV */
    set_range(0x41, 0x47, 2);           /* BNE */
    set_range(0x48, 0x4F, 2);           /* BPC */
    set_range(0x50, 0x51, 2);           /* LDF, STF */
    set_range(0x52, 0x57, 2);           /* DBNZ */
    set_range(0x58, 0x5F, 2);           /* BPC */
    set_range(0x60, 0x61, 2);           /* PUSH */
    set_range(0x68, 0x6F, 2);           /* BP */
    set_range(0x70, 0x71, 2);           /* POP */
    set_range(0x78, 0x7F, 2);           /* BP */
    g_cycles[0x80] = 2;                 /* BZ */
    set_range(0x88, 0x8F, 2);           /* BN */
    g_cycles[0x90] = 2;                 /* BNZ */
    set_range(0x98, 0x9F, 2);           /* BN */
    g_cycles[0xA0] = 2;                 /* RET */
    g_cycles[0xB0] = 2;                 /* RETI */
    g_cycles[0xC1] = 2;                 /* LDC */

    g_tables_ready = 1;
}

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static int ext_to_bank(vmue_u8 ext)
{
    if (ext & EXT_FLASH0) return VMUE_BANK_FLASH0;
    if (ext & EXT_ROM)    return VMUE_BANK_ROM;
    return VMUE_BANK_FLASH1;
}

static const vmue_u8 *code_bank(const vmue_state *vmu)
{
    switch (vmu->bank)
    {
    case VMUE_BANK_FLASH0: return vmu->flash;
    case VMUE_BANK_FLASH1: return vmu->flash + VMUE_FLASH_BANK;
    default:              return vmu->rom;
    }
}

vmue_u32 vmue_cpu_hz(const vmue_state *vmu)
{
    vmue_u8  ocr = vmu->sfr[SFR_OCR];
    vmue_u32 div = (ocr & OCR_DIV6) ? 6 : 12;
    vmue_u32 osc;
    if (ocr & OCR_CF)           osc = OSC_CF_HZ;
    else if (ocr & OCR_QUARTZ)  osc = VMUE_QUARTZ_HZ;
    else                        osc = OSC_RC_HZ;
    return osc / div;
}

/* ------------------------------------------------------------------ */
/* Audio                                                               */
/* ------------------------------------------------------------------ */

static void audio_push(vmue_state *vmu, vmue_s16 x)
{
    vmue_u32 next = (vmu->audio_head + 1) & (VMUE_AUDIO_RING - 1);
    vmue_s32 y;
    vmue_s16 s;

    /* One-pole DC blocker, y = x - x1 + 0.99 * y1 (~35 Hz corner at 22 kHz). */
    y = (vmue_s32)x - vmu->audio_x1 + ((vmu->audio_y1 * 32440L) >> 15);
    vmu->audio_x1 = x;
    vmu->audio_y1 = y;
    if (y > 32767) y = 32767;
    if (y < -32768) y = -32768;
    s = (vmue_s16)y;

    if (next == vmu->audio_tail)
        vmu->audio_tail = (vmu->audio_tail + 1) & (VMUE_AUDIO_RING - 1);   /* drop oldest */
    vmu->audio_ring[vmu->audio_head] = s;
    vmu->audio_head = next;
}

/* One timer-1 tick lasting 1/hz seconds, output level -1, 0 or +1. */
static void audio_tick(vmue_state *vmu, vmue_u32 hz, int level)
{
    if (vmu->audio_rate == 0)
        return;
    vmu->audio_sum += level;
    vmu->audio_count++;
    vmu->audio_phase += vmu->audio_rate;
    while (vmu->audio_phase >= hz)
    {
        vmue_s32 s;
        vmu->audio_phase -= hz;
        if (vmu->audio_count > 0)
            s = (vmu->audio_sum * (vmue_s32)vmu->audio_volume) / vmu->audio_count;
        else
            s = (vmue_s32)level * vmu->audio_volume;
        audio_push(vmu, (vmue_s16)s);
        vmu->audio_sum = 0;
        vmu->audio_count = 0;
    }
}

void vmue_audio_config(vmue_state *vmu, vmue_u32 sample_rate, vmue_s16 volume)
{
    vmu->audio_rate = sample_rate;
    vmu->audio_volume = volume;
    vmu->audio_sum = vmu->audio_count = 0;
    vmu->audio_phase = 0;
    vmu->audio_x1 = vmu->audio_y1 = 0;
    vmu->audio_head = vmu->audio_tail = 0;
}

vmue_u32 vmue_audio_read(vmue_state *vmu, vmue_s16 *out, vmue_u32 max_samples)
{
    vmue_u32 n = 0;
    while (n < max_samples && vmu->audio_tail != vmu->audio_head)
    {
        out[n++] = vmu->audio_ring[vmu->audio_tail];
        vmu->audio_tail = (vmu->audio_tail + 1) & (VMUE_AUDIO_RING - 1);
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* SFRs                                                                */
/* ------------------------------------------------------------------ */

static vmue_u8 sfr_read(vmue_state *vmu, vmue_u8 a)
{
    if (a == SFR_VTRBF)
    {
        vmue_u16 addr = (vmue_u16)(((vmu->sfr[SFR_VRMAD2] & 1) << 8) | vmu->sfr[SFR_VRMAD1]);
        vmue_u8  v = vmu->wram[addr];
        if (vmu->sfr[SFR_VSEL] & VSEL_INCE)
        {
            addr = (vmue_u16)((addr + 1) & WRAM_MASK);
            vmu->sfr[SFR_VRMAD1] = (vmue_u8)addr;
            vmu->sfr[SFR_VRMAD2] = (vmue_u8)(addr >> 8);
        }
        return v;
    }
    return vmu->sfr[a];
}

static void sfr_write(vmue_state *vmu, vmue_u8 a, vmue_u8 v)
{
    vmue_u8 old = vmu->sfr[a];

    switch (a)
    {
    case SFR_VTRBF:
        {
            vmue_u16 addr = (vmue_u16)(((vmu->sfr[SFR_VRMAD2] & 1) << 8) | vmu->sfr[SFR_VRMAD1]);
            vmu->wram[addr] = v;
            if (vmu->sfr[SFR_VSEL] & VSEL_INCE)
            {
                addr = (vmue_u16)((addr + 1) & WRAM_MASK);
                vmu->sfr[SFR_VRMAD1] = (vmue_u8)addr;
                vmu->sfr[SFR_VRMAD2] = (vmue_u8)(addr >> 8);
            }
        }
        return;

    case SFR_T1L:   /* user writes set the reload value */
        vmu->t1lr = v;
        if (!(vmu->sfr[SFR_T1CNT] & TCNT_LRUN))
            vmu->sfr[SFR_T1L] = v;
        return;

    case SFR_T1H:
        vmu->t1hr = v;
        if (!(vmu->sfr[SFR_T1CNT] & TCNT_HRUN))
            vmu->sfr[SFR_T1H] = v;
        return;

    case SFR_BTCR:
        if (!(v & BTCR_RUN))
            vmu->base_timer = 0;
        break;

    case SFR_PCON:
    case SFR_IP:
    case SFR_IE:
        vmu->int_not_ready = 1;
        break;

    case SFR_T0CNT:
        if (!(old & (TCNT_HRUN | TCNT_LRUN)) && (v & (TCNT_HRUN | TCNT_LRUN)))
            vmu->t0_scale = vmu->sfr[SFR_T0PRR];
        if ((old ^ v) & TCNT_LRUN)
            vmu->sfr[SFR_T0L] = vmu->sfr[SFR_T0LR];
        if ((old ^ v) & TCNT_HRUN)
            vmu->sfr[SFR_T0H] = vmu->sfr[SFR_T0HR];
        break;

    case SFR_T1CNT:
        if ((old ^ v) & TCNT_LRUN)
        {
            vmu->sfr[SFR_T1L] = vmu->t1lr;
            vmu->audio_compare = vmu->sfr[SFR_T1LC];
        }
        if ((old ^ v) & TCNT_HRUN)
            vmu->sfr[SFR_T1H] = vmu->t1hr;
        break;

    default:
        break;
    }
    vmu->sfr[a] = v;
}

/* ------------------------------------------------------------------ */
/* Memory map                                                          */
/* ------------------------------------------------------------------ */

vmue_u8 vmue_mem_read(vmue_state *vmu, vmue_u16 addr)
{
    addr &= VMUE_DATA_MASK;
#ifdef VMUE_TRACE
    vmue_trace_mem(vmu, addr, 0, 0);
#endif
    if (addr < VMUE_SFR_BASE)
        return vmu->ram[(vmu->sfr[SFR_PSW] & PSW_RAMBK0) ? 1 : 0][addr];
    if (addr < VMUE_XRAM_BASE)
        return sfr_read(vmu, (vmue_u8)(addr - VMUE_SFR_BASE));

    addr -= VMUE_XRAM_BASE;
    switch (vmu->sfr[SFR_XBNK])
    {
    case 0:
    case 1:
        if ((addr & (XRAM_LINE - 1)) >= XRAM_LINE_USED)
            return OPEN_BUS;
        return vmu->xram[vmu->sfr[SFR_XBNK]][addr];
    case XBNK_ICONS:
        if (addr >= XICON_BYTES)
            return OPEN_BUS;
        return vmu->xram[XBNK_ICONS][addr];
    default:
        return OPEN_BUS;
    }
}

void vmue_mem_write(vmue_state *vmu, vmue_u16 addr, vmue_u8 value)
{
    addr &= VMUE_DATA_MASK;
#ifdef VMUE_TRACE
    vmue_trace_mem(vmu, addr, value, 1);
#endif
    if (addr < VMUE_SFR_BASE)
    {
        vmu->ram[(vmu->sfr[SFR_PSW] & PSW_RAMBK0) ? 1 : 0][addr] = value;
        return;
    }
    if (addr < VMUE_XRAM_BASE)
    {
        sfr_write(vmu, (vmue_u8)(addr - VMUE_SFR_BASE), value);
        return;
    }

    addr -= VMUE_XRAM_BASE;
    switch (vmu->sfr[SFR_XBNK])
    {
    case 0:
    case 1:
        if ((addr & (XRAM_LINE - 1)) < XRAM_LINE_USED)
            vmu->xram[vmu->sfr[SFR_XBNK]][addr] = value;
        return;
    case XBNK_ICONS:
        if (addr < XICON_BYTES)
            vmu->xram[XBNK_ICONS][addr] = value;
        return;
    default:
        return;
    }
}

static void push(vmue_state *vmu, vmue_u8 v)
{
    vmu->sfr[SFR_SP]++;
    vmu->ram[0][vmu->sfr[SFR_SP]] = v;
}

static vmue_u8 pop(vmue_state *vmu)
{
    vmue_u8 v = vmu->ram[0][vmu->sfr[SFR_SP]];
    vmu->sfr[SFR_SP]--;
    return v;
}

/* Address held in indirect register Rj (VMD-44). */
static vmue_u16 ri_addr(vmue_state *vmu, int j)
{
    vmue_u16 reg = (vmue_u16)(((vmu->sfr[SFR_PSW] & PSW_IRBK) >> 1) | j);
    return (vmue_u16)(((j & 2) ? VMUE_SFR_BASE : 0) | vmue_mem_read(vmu, reg));   /* R2/R3: SFRs and XRAM */
}

/* ------------------------------------------------------------------ */
/* Interrupts                                                          */
/* ------------------------------------------------------------------ */

static vmue_u16 find_interrupt(const vmue_state *vmu, int high_only)
{
    vmue_u8 ip = vmu->sfr[SFR_IP];
    vmue_u8 t0 = vmu->sfr[SFR_T0CNT];
    vmue_u8 t1 = vmu->sfr[SFR_T1CNT];
    vmue_u8 bt = vmu->sfr[SFR_BTCR];
    vmue_u8 i23 = vmu->sfr[SFR_I23CR];

    /* each source: requested when both its enable and its flag are set */
    const vmue_u8 tl = TCNT_LIE | TCNT_LOVF, th = TCNT_HIE | TCNT_HOVF;
    const vmue_u8 bt0 = BTCR_INT0_IE | BTCR_INT0_FLAG, bt1 = BTCR_INT1_IE | BTCR_INT1_FLAG;
    const vmue_u8 i2 = I23CR_INT2_IE | I23CR_INT2_FLAG, sc = SCON_IE | SCON_END;
    const vmue_u8 p3 = P3INT_IE | P3INT_FLAG;

    if ((!high_only || (ip & IP_INT2_T0L)) && ((t0 & tl) == tl || (i23 & i2) == i2))
        return VEC_INT2_T0L;
    if ((!high_only || (ip & IP_INT3_BT)) && ((bt & bt0) == bt0 || (bt & bt1) == bt1))
        return VEC_INT3_BT;
    if ((!high_only || (ip & IP_T0H)) && (t0 & th) == th)
        return VEC_T0H;
    if ((!high_only || (ip & IP_T1)) && ((t1 & tl) == tl || (t1 & th) == th))
        return VEC_T1;
    if ((!high_only || (ip & IP_SIO0)) && (vmu->sfr[SFR_SCON0] & sc) == sc)
        return VEC_SIO0;
    if ((!high_only || (ip & IP_SIO1)) && (vmu->sfr[SFR_SCON1] & sc) == sc)
        return VEC_SIO1;
    /* Maple (VEC_MAPLE) is never raised: no Maple bus. */
    if ((!high_only || (ip & IP_P3)) && (vmu->sfr[SFR_P3INT] & p3) == p3)
        return VEC_P3;
    return NO_INT;
}

static vmue_u16 check_interrupt(const vmue_state *vmu)
{
    vmue_u8  ie = vmu->sfr[SFR_IE];
    vmue_u8  i01 = vmu->sfr[SFR_I01CR];
    vmue_u16 v;

    /* Highest-priority sources are taken even with the master enable off. */
    if (!(ie & IE_IE0) && (i01 & (I01CR_INT0_IE | I01CR_INT0_FLAG)) == (I01CR_INT0_IE | I01CR_INT0_FLAG))
        return VEC_INT0;
    if (!(ie & (IE_IE0 | IE_IE1)) && (i01 & (I01CR_INT1_IE | I01CR_INT1_FLAG)) == (I01CR_INT1_IE | I01CR_INT1_FLAG))
        return VEC_INT1;
    if (!(ie & IE_IE7))
        return NO_INT;

    v = find_interrupt(vmu, 1);
    if (v == NO_INT)
        v = find_interrupt(vmu, 0);
    return v;
}

static void request_level_interrupts(vmue_state *vmu)
{
    vmue_u8 i01 = vmu->sfr[SFR_I01CR];
    vmue_u8 p7 = vmu->sfr[SFR_P7];
    vmue_u8 p3int = vmu->sfr[SFR_P3INT];

    /* INT0 / INT1 on P70 / P71's level, P3 while a button is held */
    if ((i01 & I01CR_INT0_IE) && (i01 & I01CR_INT0_LEVEL)
        && (((p7 & P7_DOCKED) != 0) == ((i01 & I01CR_INT0_HIGH) != 0)))
        i01 |= I01CR_INT0_FLAG;
    if ((i01 & I01CR_INT1_IE) && (i01 & I01CR_INT1_LEVEL)
        && (((p7 & P7_BATTERY_OK) != 0) == ((i01 & I01CR_INT1_HIGH) != 0)))
        i01 |= I01CR_INT1_FLAG;
    vmu->sfr[SFR_I01CR] = i01;

    if ((p3int & P3INT_IE) && (p3int & P3INT_CONT) && vmu->sfr[SFR_P3] != P3_NONE)
        vmu->sfr[SFR_P3INT] = (vmue_u8)(p3int | P3INT_FLAG);
}

static int service_interrupt(vmue_state *vmu, vmue_u16 vector)
{
    if (vmu->int_not_ready)
    {
        vmu->int_not_ready = 0;
        return 0;
    }
    if (vmu->int_count >= 1 || vector == NO_INT)
        return 0;

    vmu->int_count++;
    /* Leaving HALT goes through the PCON write path, like DreamPotato. */
    sfr_write(vmu, SFR_PCON, (vmue_u8)(vmu->sfr[SFR_PCON] & ~PCON_HALT));
    push(vmu, (vmue_u8)vmu->pc);
    push(vmu, (vmue_u8)(vmu->pc >> 8));
    vmu->pc = vector;
    return 1;
}

static int handle_interrupts(vmue_state *vmu, vmue_u16 vector)
{
    request_level_interrupts(vmu);
    return service_interrupt(vmu, vector);
}

/* ------------------------------------------------------------------ */
/* Timers                                                              */
/* ------------------------------------------------------------------ */

static void tick_timer0(vmue_state *vmu, vmue_u32 cycles)
{
    vmue_u8  t0cnt = vmu->sfr[SFR_T0CNT];
    vmue_u32 ticks = 0, i;
    vmue_u8  t0l, t0h;

    if (!(t0cnt & (TCNT_HRUN | TCNT_LRUN)))
        return;

    for (i = 0; i < cycles; i++)
    {
        vmu->t0_scale++;
        if (vmu->t0_scale == 0)
        {
            ticks++;
            vmu->t0_scale = vmu->sfr[SFR_T0PRR];
        }
    }
    if (ticks == 0)
        return;

    t0l = vmu->sfr[SFR_T0L];
    t0h = vmu->sfr[SFR_T0H];
    for (i = 0; i < ticks; i++)
    {
        int low_ovf = 0;
        if (t0cnt & TCNT_LRUN)
        {
            t0l++;
            if (t0l == 0)
            {
                low_ovf = 1;
                t0l = vmu->sfr[SFR_T0LR];
                if (!(t0cnt & TCNT_LONG))
                    t0cnt |= TCNT_LOVF;
            }
        }
        if (t0cnt & TCNT_HRUN)
        {
            if (!(t0cnt & TCNT_LONG) || low_ovf)
            {
                t0h++;
                if (t0h == 0)
                {
                    t0h = vmu->sfr[SFR_T0HR];
                    t0cnt |= TCNT_HOVF;
                }
            }
        }
    }
    vmu->sfr[SFR_T0L] = t0l;
    vmu->sfr[SFR_T0H] = t0h;
    vmu->sfr[SFR_T0CNT] = t0cnt;
}

static void tick_timer1(vmue_state *vmu, vmue_u32 cycles)
{
    vmue_u8  t1cnt = vmu->sfr[SFR_T1CNT];
    vmue_u32 n = cycles, hz = vmue_cpu_hz(vmu), i;
    int     lrun = (t1cnt & TCNT_LRUN) != 0;
    int     hrun = (t1cnt & TCNT_HRUN) != 0;
    int     lng = (t1cnt & TCNT_LONG) != 0;
    vmue_u8  t1l, t1h;

    if (!lrun && !hrun)
    {
        /* Timer stopped: keep audio time moving with silence. */
        if (vmu->audio_rate)
            for (i = 0; i < n; i++)
                audio_tick(vmu, hz, 0);
        return;
    }

    /* VMD-80: 16-bit mode with only T1L running counts at twice the cycle clock. */
    if (!hrun && lrun && lng)
    {
        n *= 2;
        hz *= 2;
    }

    t1l = vmu->sfr[SFR_T1L];
    t1h = vmu->sfr[SFR_T1H];
    for (i = 0; i < n; i++)
    {
        int pulse = t1l >= vmu->audio_compare;
        int low_ovf = 0;

        if (pulse) vmu->sfr[SFR_P1] |= P1_SOUND;
        else       vmu->sfr[SFR_P1] &= (vmue_u8)~P1_SOUND;
        /* Only the 8-bit modes drive the piezo. Programs that cascade T1 as a
         * 16-bit counter (PNA uses it to pace frames) would otherwise buzz at
         * T1L's overflow rate; the DreamPotato behaviour did exactly that. */
        audio_tick(vmu, hz, (lrun && !lng) ? (pulse ? 1 : -1) : 0);

        if (lrun)
        {
            t1l++;
            if (t1l == 0)
            {
                t1l = vmu->t1lr;
                if (t1cnt & T1CNT_ELDT1C)
                    vmu->audio_compare = vmu->sfr[SFR_T1LC];
                t1cnt |= TCNT_LOVF;
                low_ovf = 1;
            }
        }
        if (hrun && (!lng || low_ovf))
        {
            t1h++;
            if (t1h == 0)
            {
                t1h = vmu->t1hr;
                t1cnt |= TCNT_HOVF;
            }
        }
    }
    vmu->sfr[SFR_T1L] = t1l;
    vmu->sfr[SFR_T1H] = t1h;
    vmu->sfr[SFR_T1CNT] = t1cnt;
}

static void tick_cpu_timers(vmue_state *vmu, vmue_u32 cycles)
{
    tick_timer0(vmu, cycles);
    tick_timer1(vmu, cycles);
}

/* CPU cycles -> 32768 Hz quartz ticks, keeping the remainder. */
static vmue_u32 cycles_to_quartz(vmue_state *vmu, vmue_u32 cycles)
{
    vmue_u8  ocr = vmu->sfr[SFR_OCR];
    vmue_u32 div = (ocr & OCR_DIV6) ? 6 : 12;
    vmue_u32 osc, q = 0;

    if (!(ocr & OCR_CF) && (ocr & OCR_QUARTZ))
        return cycles * div;            /* running from quartz: exact */

    osc = (ocr & OCR_CF) ? OSC_CF_HZ : OSC_RC_HZ;
    vmu->osc_phase += cycles * VMUE_QUARTZ_HZ * div;
    if (vmu->osc_phase >= osc * 4)
    {
        q = vmu->osc_phase / osc;
        vmu->osc_phase -= q * osc;
    }
    else
    {
        while (vmu->osc_phase >= osc)
        {
            vmu->osc_phase -= osc;
            q++;
        }
    }
    return q;
}

static void tick_base_timer(vmue_state *vmu, vmue_u32 quartz, vmue_u32 cycles)
{
    vmue_u8  btcr = vmu->sfr[SFR_BTCR];
    vmue_u8  isl = vmu->sfr[SFR_ISL];
    vmue_u32 elapsed = ((isl & ISL_BT_CLOCK) == ISL_BT_CYCLE) ? cycles : quartz;
    vmue_u32 cur = vmu->base_timer, nxt, r1, r0;

    if (elapsed == 0)
        return;

    nxt = cur + elapsed;
    switch (btcr & BTCR_INT1_CYCLE)     /* periods, in counts */
    {
    case 0x00: r1 = 0x20; break;
    case 0x10: r1 = 0x80; break;
    case 0x20: r1 = (btcr & BTCR_INT0_FAST) ? 0x800 : 0x200; break;
    default:   r1 = 0x800; break;
    }
    r0 = (btcr & BTCR_INT0_FAST) ? 0x40 : 0x4000;

    if (cur / r1 < nxt / r1) btcr |= BTCR_INT1_FLAG;
    if (cur / r0 < nxt / r0) btcr |= BTCR_INT0_FLAG;

    vmu->base_timer = (vmue_u16)(nxt & BT_MASK);
    if (!(btcr & BTCR_RUN))
        vmu->base_timer = 0;
    vmu->sfr[SFR_BTCR] = btcr;
}

/* ------------------------------------------------------------------ */
/* Instruction helpers                                                 */
/* ------------------------------------------------------------------ */

#define ACC (vmu->sfr[SFR_ACC])
#define PSW (vmu->sfr[SFR_PSW])

static vmue_u8 operand(vmue_state *vmu, vmue_u8 b0, vmue_u8 b1)
{
    int m = b0 & 7;
    if (m == 1) return b1;
    if (m < 4)  return vmue_mem_read(vmu, (vmue_u16)(((b0 & 1) << 8) | b1));
    return vmue_mem_read(vmu, ri_addr(vmu, b0 & 3));
}

static vmue_u16 operand_addr(vmue_state *vmu, vmue_u8 b0, vmue_u8 b1)
{
    if ((b0 & 7) < 4)
        return (vmue_u16)(((b0 & 1) << 8) | b1);
    return ri_addr(vmu, b0 & 3);
}

static vmue_u16 op_size(vmue_u8 b0)
{
    return (vmue_u16)(((b0 & 7) < 4) ? 2 : 1);
}

static void set_flag(vmue_state *vmu, vmue_u8 mask, int on)
{
    if (on) PSW |= mask;
    else    PSW &= (vmue_u8)~mask;
}

static void stf(vmue_state *vmu)
{
    vmue_u16 a16 = (vmue_u16)(vmu->sfr[SFR_TRL] | (vmu->sfr[SFR_TRH] << 8));
    vmue_u8  v = ACC;

    if (vmu->sfr[SFR_FPR] & FPR_UNLOCK)
    {
        if (vmu->flash_seq == 0 && a16 == FLASH_CMD_ADDR1 && v == FLASH_CMD1)           vmu->flash_seq = 1;
        else if (vmu->flash_seq == 1 && a16 == FLASH_CMD_ADDR2 && v == FLASH_CMD2)      vmu->flash_seq = 2;
        else if (vmu->flash_seq == 2 && a16 == FLASH_CMD_ADDR1 && v == FLASH_CMD_WRITE) vmu->flash_seq = 3;
        else                                                        vmu->flash_seq = 0;
        return;
    }
    if (vmu->flash_seq >= 3)
    {
        vmue_u32 a17 = a16 | ((vmu->sfr[SFR_FPR] & FPR_BANK) ? (vmue_u32)VMUE_FLASH_BANK : 0);
        vmu->flash[a17] = v;
        vmu->flash_writes++;
        vmu->flash_seq++;
        if (vmu->flash_seq == 3 + FLASH_PAGE)
            vmu->flash_seq = 0;
    }
}

/* Execute the instruction at pc. Timers have already been ticked. */
static void execute(vmue_state *vmu, const vmue_u8 *code)
{
    vmue_u16 pc = vmu->pc;
    vmue_u8  b0 = code[pc];
    vmue_u8  b1 = code[(vmue_u16)(pc + 1)];
    vmue_u8  b2 = code[(vmue_u16)(pc + 2)];
    vmue_u8  lo = (vmue_u8)(b0 & 0x0F);
    vmue_u8  l, r, res;
    vmue_u16 addr;
    int     c;

#ifdef VMUE_TRACE
    vmue_trace_exec(vmu, pc, b0, b1, b2);
#endif

    /* Bit-addressed forms: x8-xF */
    if (lo >= 8 && (b0 & 0xE0) != 0x00 && (b0 & 0xE0) != 0x20)
    {
        vmue_u16 d9 = (vmue_u16)(((b0 & 0x10) << 4) | b1);
        vmue_u8  bit = (vmue_u8)(1 << (b0 & 7));
        vmue_u8  v;
        switch (b0 & 0xE0)
        {
        case 0x40:  /* BPC */
            v = vmue_mem_read(vmu, d9);
            vmu->pc = (vmue_u16)(pc + 3);
            if (v & bit)
                vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b2);
            vmue_mem_write(vmu, d9, (vmue_u8)(v & ~bit));
            return;
        case 0x60:  /* BP */
            v = vmue_mem_read(vmu, d9);
            vmu->pc = (vmue_u16)(pc + 3);
            if (v & bit)
                vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b2);
            return;
        case 0x80:  /* BN */
            v = vmue_mem_read(vmu, d9);
            vmu->pc = (vmue_u16)(pc + 3);
            if (!(v & bit))
                vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b2);
            return;
        case 0xA0:  /* NOT1 */
            v = vmue_mem_read(vmu, d9);
            vmue_mem_write(vmu, d9, (vmue_u8)(v ^ bit));
            vmu->pc = (vmue_u16)(pc + 2);
            return;
        case 0xC0:  /* CLR1 */
            v = vmue_mem_read(vmu, d9);
            vmue_mem_write(vmu, d9, (vmue_u8)(v & ~bit));
            vmu->pc = (vmue_u16)(pc + 2);
            return;
        default:    /* 0xE0: SET1 */
            v = vmue_mem_read(vmu, d9);
            vmue_mem_write(vmu, d9, (vmue_u8)(v | bit));
            vmu->pc = (vmue_u16)(pc + 2);
            return;
        }
    }

    /* JMP / CALL a12: x8-xF in rows 0,1 (CALL) and 2,3 (JMP) */
    if (lo >= 8)
    {
        vmue_u16 a12 = (vmue_u16)(((((b0 & 0x10) >> 1) | (b0 & 7)) << 8) | b1);
        vmue_u16 next = (vmue_u16)(pc + 2);
        if ((b0 & 0xE0) == 0x00)
        {
            push(vmu, (vmue_u8)next);
            push(vmu, (vmue_u8)(next >> 8));
        }
        vmu->pc = (vmue_u16)((next & 0xF000) | a12);
        return;
    }

    switch (b0)
    {
    case 0x00: vmu->pc = (vmue_u16)(pc + 1); return;                                  /* NOP */
    case 0x01: vmu->pc = (vmue_u16)(pc + 2 + (vmue_s8)b1); return;                     /* BR */
    case 0x10:                                                                       /* CALLR */
        vmu->pc = (vmue_u16)(pc + 3);
        push(vmu, (vmue_u8)vmu->pc);
        push(vmu, (vmue_u8)(vmu->pc >> 8));
        vmu->pc = (vmue_u16)(vmu->pc - 1 + (vmue_u16)(b1 | (b2 << 8)));
        return;
    case 0x11:                                                                       /* BRF */
        vmu->pc = (vmue_u16)(pc + 3 - 1 + (vmue_u16)(b1 | (b2 << 8)));
        return;
    case 0x20:                                                                       /* CALLF */
        vmu->pc = (vmue_u16)(pc + 3);
        push(vmu, (vmue_u8)vmu->pc);
        push(vmu, (vmue_u8)(vmu->pc >> 8));
        vmu->pc = (vmue_u16)((b1 << 8) | b2);
        return;
    case 0x21:                                                                       /* JMPF */
        vmu->pc = (vmue_u16)((b1 << 8) | b2);
        vmu->bank = (vmue_u8)ext_to_bank(vmu->sfr[SFR_EXT]);
        return;
    case 0x30:                                                                       /* MUL */
        {
            vmue_u32 m = (vmue_u32)((ACC << 8) | vmu->sfr[SFR_C]) * vmu->sfr[SFR_B];
            vmu->sfr[SFR_B] = (vmue_u8)(m >> 16);
            ACC = (vmue_u8)(m >> 8);
            vmu->sfr[SFR_C] = (vmue_u8)m;
            set_flag(vmu, PSW_OV, vmu->sfr[SFR_B] != 0);
            set_flag(vmu, PSW_CY, 0);
        }
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0x40:                                                                       /* DIV */
        if (vmu->sfr[SFR_B] == 0)
        {
            ACC = 0xFF;
            set_flag(vmu, PSW_OV, 1);
        }
        else
        {
            vmue_u16 n = (vmue_u16)((ACC << 8) | vmu->sfr[SFR_C]);
            vmue_u16 q = (vmue_u16)(n / vmu->sfr[SFR_B]);
            vmue_u8  m = (vmue_u8)(n % vmu->sfr[SFR_B]);
            ACC = (vmue_u8)(q >> 8);
            vmu->sfr[SFR_C] = (vmue_u8)q;
            vmu->sfr[SFR_B] = m;
            set_flag(vmu, PSW_OV, 0);
        }
        set_flag(vmu, PSW_CY, 0);
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0x50:                                                                       /* LDF */
        {
            vmue_u32 a17 = (vmue_u32)(vmu->sfr[SFR_TRL] | (vmu->sfr[SFR_TRH] << 8))
                        | ((vmu->sfr[SFR_FPR] & FPR_BANK) ? (vmue_u32)VMUE_FLASH_BANK : 0);
            ACC = vmu->flash[a17];
        }
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0x51:                                                                       /* STF */
        stf(vmu);
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0x60: case 0x61:                                                            /* PUSH */
        push(vmu, vmue_mem_read(vmu, (vmue_u16)(((b0 & 1) << 8) | b1)));
        vmu->pc = (vmue_u16)(pc + 2);
        return;
    case 0x70: case 0x71:                                                            /* POP */
        {
            vmue_u8 v = pop(vmu);
            vmue_mem_write(vmu, (vmue_u16)(((b0 & 1) << 8) | b1), v);
        }
        vmu->pc = (vmue_u16)(pc + 2);
        return;
    case 0x80: vmu->pc = (vmue_u16)(pc + 2); if (ACC == 0) vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b1); return;  /* BZ */
    case 0x90: vmu->pc = (vmue_u16)(pc + 2); if (ACC != 0) vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b1); return;  /* BNZ */
    case 0xA0:                                                                       /* RET */
        {
            vmue_u8 h = pop(vmu);
            vmue_u8 lw = pop(vmu);
            vmu->pc = (vmue_u16)((h << 8) | lw);
        }
        return;
    case 0xB0:                                                                       /* RETI */
        {
            vmue_u8 h, lw;
            vmu->int_not_ready = 1;
            if (vmu->int_count > 0)
                vmu->int_count--;
            h = pop(vmu);
            lw = pop(vmu);
            vmu->pc = (vmue_u16)((h << 8) | lw);
        }
        return;
    case 0xC0:                                                                       /* ROR */
        ACC = (vmue_u8)((ACC >> 1) | ((ACC & 1) ? 0x80 : 0));
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0xC1:                                                                       /* LDC */
        {
            vmue_u16 a = (vmue_u16)(((vmu->sfr[SFR_TRH] << 8) | vmu->sfr[SFR_TRL]) + ACC);
            ACC = code ? code[a] : 0;
        }
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0xD0:                                                                       /* RORC */
        {
            int nc = ACC & 1;
            ACC = (vmue_u8)(((PSW & PSW_CY) ? 0x80 : 0) | (ACC >> 1));
            set_flag(vmu, PSW_CY, nc);
        }
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0xE0:                                                                       /* ROL */
        ACC = (vmue_u8)((ACC << 1) | (ACC >> 7));
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    case 0xF0:                                                                       /* ROLC */
        {
            int s = (ACC << 1) | ((PSW & PSW_CY) ? 1 : 0);
            set_flag(vmu, PSW_CY, (s & 0x100) != 0);
            ACC = (vmue_u8)s;
        }
        vmu->pc = (vmue_u16)(pc + 1);
        return;
    default:
        break;
    }

    /* Remaining rows: low nibble 1-7 selects #i8 / d9 / @Ri (or the special cases below). */
    switch (b0 & 0xF0)
    {
    case 0x00:                                                                       /* LD */
        ACC = operand(vmu, b0, b1);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0x10:                                                                       /* ST */
        vmue_mem_write(vmu, operand_addr(vmu, b0, b1), ACC);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0x20:                                                                       /* MOV #i8 */
        if (lo < 4)
        {
            vmue_mem_write(vmu, (vmue_u16)(((b0 & 1) << 8) | b1), b2);
            vmu->pc = (vmue_u16)(pc + 3);
        }
        else
        {
            vmue_mem_write(vmu, ri_addr(vmu, b0 & 3), b1);
            vmu->pc = (vmue_u16)(pc + 2);
        }
        return;
    case 0x30:                                                                       /* BE */
    case 0x40:                                                                       /* BNE */
        if (lo == 1)       { l = ACC; r = b1; }
        else if (lo < 4)   { l = ACC; r = vmue_mem_read(vmu, (vmue_u16)(((b0 & 1) << 8) | b1)); }
        else               { l = vmue_mem_read(vmu, ri_addr(vmu, b0 & 3)); r = b1; }
        set_flag(vmu, PSW_CY, l < r);
        vmu->pc = (vmue_u16)(pc + 3);
        if (((b0 & 0xF0) == 0x30) == (l == r))
            vmu->pc = (vmue_u16)(vmu->pc + (vmue_s8)b2);
        return;
    case 0x50:                                                                       /* DBNZ */
        {
            vmue_s8 rel;
            vmue_u8 v;
            if (lo < 4) { addr = (vmue_u16)(((b0 & 1) << 8) | b1); rel = (vmue_s8)b2; vmu->pc = (vmue_u16)(pc + 3); }
            else        { addr = ri_addr(vmu, b0 & 3);           rel = (vmue_s8)b1; vmu->pc = (vmue_u16)(pc + 2); }
            v = (vmue_u8)(vmue_mem_read(vmu, addr) - 1);
            vmue_mem_write(vmu, addr, v);
            if (v != 0)
                vmu->pc = (vmue_u16)(vmu->pc + rel);
        }
        return;
    case 0x60:                                                                       /* INC */
    case 0x70:                                                                       /* DEC */
        addr = operand_addr(vmu, b0, b1);
        res = vmue_mem_read(vmu, addr);
        res = (vmue_u8)(((b0 & 0xF0) == 0x60) ? res + 1 : res - 1);
        vmue_mem_write(vmu, addr, res);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0x80:                                                                       /* ADD */
        r = operand(vmu, b0, b1);
        l = ACC;
        res = (vmue_u8)(l + r);
        ACC = res;
        set_flag(vmu, PSW_CY, res < l);
        set_flag(vmu, PSW_AC, (l & 0xF) + (r & 0xF) > 0xF);
        set_flag(vmu, PSW_OV, ((l & 0x80) && (r & 0x80) && !(res & 0x80)) || (!(l & 0x80) && !(r & 0x80) && (res & 0x80)));
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0x90:                                                                       /* ADDC */
        {
            int sum;
            vmue_u8 lc;
            r = operand(vmu, b0, b1);
            l = ACC;
            c = (PSW & PSW_CY) ? 1 : 0;
            sum = l + c + r;
            res = (vmue_u8)sum;
            ACC = res;
            lc = (vmue_u8)(l + c);
            set_flag(vmu, PSW_CY, sum > 0xFF);
            set_flag(vmu, PSW_AC, (l & 0xF) + c + (r & 0xF) > 0xF);
            set_flag(vmu, PSW_OV, ((lc & 0x80) && (r & 0x80) && !(res & 0x80)) || (!(lc & 0x80) && !(r & 0x80) && (res & 0x80)));
        }
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0xA0:                                                                       /* SUB */
        r = operand(vmu, b0, b1);
        l = ACC;
        res = (vmue_u8)(l - r);
        ACC = res;
        set_flag(vmu, PSW_CY, l < r);
        set_flag(vmu, PSW_AC, (l & 0xF) < (r & 0xF));
        set_flag(vmu, PSW_OV, ((l & 0x80) && !(r & 0x80) && !(res & 0x80)) || (!(l & 0x80) && (r & 0x80) && (res & 0x80)));
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0xB0:                                                                       /* SUBC */
        {
            int sum;
            vmue_u8 lc;
            r = operand(vmu, b0, b1);
            l = ACC;
            c = (PSW & PSW_CY) ? 1 : 0;
            sum = l - c - r;
            res = (vmue_u8)sum;
            ACC = res;
            lc = (vmue_u8)(l + c);
            set_flag(vmu, PSW_CY, sum < 0);
            set_flag(vmu, PSW_AC, (l & 0xF) - c - (r & 0xF) < 0);
            set_flag(vmu, PSW_OV, ((lc & 0x80) && !(r & 0x80) && !(res & 0x80)) || (!(lc & 0x80) && (r & 0x80) && (res & 0x80)));
        }
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0xC0:                                                                       /* XCH */
        {
            vmue_u8 v;
            addr = operand_addr(vmu, b0, b1);
            v = vmue_mem_read(vmu, addr);
            vmue_mem_write(vmu, addr, ACC);
            ACC = v;
        }
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0xD0:                                                                       /* OR */
        ACC |= operand(vmu, b0, b1);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    case 0xE0:                                                                       /* AND */
        ACC &= operand(vmu, b0, b1);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    default:                                                                         /* 0xF0: XOR */
        ACC ^= operand(vmu, b0, b1);
        vmu->pc = (vmue_u16)(pc + op_size(b0));
        return;
    }
}

/* ------------------------------------------------------------------ */
/* Stepping                                                            */
/* ------------------------------------------------------------------ */

vmue_u32 vmue_step(vmue_state *vmu)
{
    vmue_u32 cycles, q;
    vmue_u16 vector;

    if (vmu->status != VMUE_RUNNING)
        return 1;

    if (vmu->bank == VMUE_BANK_ROM && vmu->rom != 0 && vmu->pc == VMUE_BIOS_EXIT_EX && !vmu->bios_menu)
    {
        /* EXIT_EX with an official BIOS: normally returns to its own system menu (clock
           mode); stop here as with HLE routines, allowing the frontend to handle exit. */
        vmu->status = VMUE_EXITED;
        return 1;
    }
    if (vmu->bank == VMUE_BANK_ROM && vmu->rom == 0)
    {
        /* Program invoked the BIOS: execute native HLE routine. Interrupts are
           inhibited while executing HLE routines; execution returns directly to flash. */
        cycles = vmue_hle_call(vmu);
        tick_cpu_timers(vmu, cycles);
        request_level_interrupts(vmu);
    }
    else
    {
        vector = check_interrupt(vmu);
        if (vmu->sfr[SFR_PCON] & PCON_HALT)
        {
            cycles = 1;
            tick_cpu_timers(vmu, 1);
        }
        else
        {
            const vmue_u8 *code = code_bank(vmu);
            cycles = g_cycles[code[vmu->pc]];
            tick_cpu_timers(vmu, cycles);
            execute(vmu, code);
        }
        if (handle_interrupts(vmu, vector))
        {
            tick_cpu_timers(vmu, 2);
            cycles += 2;
        }
    }

    q = cycles_to_quartz(vmu, cycles);
    tick_base_timer(vmu, q, cycles);
    vmu->total_ticks += q;
    return q;
}

void vmue_run(vmue_state *vmu, vmue_u32 quartz_ticks)
{
    vmue_s32 remaining = (vmue_s32)quartz_ticks - vmu->overrun;
    while (remaining > 0)
    {
        if (vmu->status != VMUE_RUNNING)
        {
            remaining = 0;
            break;
        }
        remaining -= (vmue_s32)vmue_step(vmu);
    }
    vmu->overrun = -remaining;
}

/* ------------------------------------------------------------------ */
/* Setup                                                               */
/* ------------------------------------------------------------------ */

void vmue_reset(vmue_state *vmu)
{
    const vmue_u8 *rom = vmu->rom;
    vmue_u8 *p = (vmue_u8 *)vmu;
    vmue_u32 i, n = (vmue_u32)((vmue_u8 *)&vmu->flash[0] - p);
    vmue_u32 rate = vmu->audio_rate;
    vmue_s16 vol = vmu->audio_volume;

    build_tables();

    /* Clear everything except flash contents. */
    for (i = 0; i < n; i++) p[i] = 0;
    p = (vmue_u8 *)&vmu->ram[0][0];
    n = (vmue_u32)(sizeof(vmue_state) - ((vmue_u8 *)&vmu->ram[0][0] - (vmue_u8 *)vmu));
    for (i = 0; i < n; i++) p[i] = 0;

    vmu->rom = rom;
    vmu->audio_rate = rate;
    vmu->audio_volume = vol;

    /* Power-on SFR values, as DreamPotato sets them so it can run without a BIOS. */
    sfr_write(vmu, SFR_IE, IE_IE7);
    sfr_write(vmu, SFR_EXT, EXT_ROM);
    sfr_write(vmu, SFR_P1FCR, 0xBF);
    sfr_write(vmu, SFR_P3INT, 0xFD);
    sfr_write(vmu, SFR_P3, P3_NONE);
    sfr_write(vmu, SFR_P7, P7_BATTERY_OK);          /* not docked */
    sfr_write(vmu, SFR_ISL, 0xC0);
    sfr_write(vmu, SFR_VSEL, 0xFC);
    sfr_write(vmu, SFR_BTCR, BTCR_RUN | BTCR_INT0_IE);
    sfr_write(vmu, SFR_VCCR, VCCR_LCD_ON);
    sfr_write(vmu, SFR_SP, SP_START);
    vmu->bank = VMUE_BANK_ROM;
    vmu->pc = 0;
}

void vmue_init(vmue_state *vmu, const vmue_u8 *rom_or_null)
{
    vmue_u32 i;
    vmue_u8 *p = (vmue_u8 *)vmu;
    for (i = 0; i < sizeof(vmue_state); i++)
        p[i] = 0;
    for (i = 0; i < VMUE_FLASH_SIZE; i++)
        vmu->flash[i] = 0x00;
    vmu->rom = rom_or_null;
    vmue_reset(vmu);
}

/* Hardware state configured by the BIOS when launching a game (HardwareInit + GameModeLaunch). */
static void boot_like_bios(vmue_state *vmu, vmue_u32 size)
{
    vmue_u32 blocks = (size + VMUE_BLOCK_SIZE - 1) / VMUE_BLOCK_SIZE;

    sfr_write(vmu, SFR_OCR, 0xA3);                  /* quartz /6 */
    sfr_write(vmu, SFR_IE, IE_IE7 | IE_IE1 | IE_IE0);
    sfr_write(vmu, SFR_IP, IP_INT3_BT);
    sfr_write(vmu, SFR_BTCR, BTCR_RUN | BTCR_INT0_IE);                 /* base timer on, int0 every 0.5 s */
    sfr_write(vmu, SFR_ISL, 0xC0);
    sfr_write(vmu, SFR_MCR, 0x09);
    sfr_write(vmu, SFR_CNR, 0x05);
    sfr_write(vmu, SFR_TDR, 0x20);
    sfr_write(vmu, SFR_VCCR, VCCR_LCD_ON);
    sfr_write(vmu, SFR_STAD, 0x00);
    sfr_write(vmu, SFR_P1DDR, P1_SOUND);       /* P17 an output */
    sfr_write(vmu, SFR_P1FCR, 0xBF);
    sfr_write(vmu, SFR_P1, 0xC0);
    sfr_write(vmu, SFR_P3DDR, 0x00);
    sfr_write(vmu, SFR_P3INT, P3INT_IE | P3INT_CONT);
    sfr_write(vmu, SFR_P3, P3_NONE);
    sfr_write(vmu, SFR_I01CR, 0x00);
    sfr_write(vmu, SFR_I23CR, 0x00);
    sfr_write(vmu, SFR_SCON0, 0x00);
    sfr_write(vmu, SFR_SCON1, 0x00);
    sfr_write(vmu, SFR_T1L, 0xFF);                  /* T1LR */
    sfr_write(vmu, SFR_T1LC, 0xFF);
    sfr_write(vmu, SFR_T1CNT, 0x00);
    sfr_write(vmu, SFR_T0CNT, 0x00);
    sfr_write(vmu, SFR_FPR, FPR_BANK);

    /* Game icon on */
    vmu->xram[XBNK_ICONS][XICON_FILE] = 0x00;
    vmu->xram[XBNK_ICONS][XICON_GAME] = VMUE_ICON_GAME;
    vmu->xram[XBNK_ICONS][XICON_CLOCK] = 0x00;
    sfr_write(vmu, SFR_XBNK, 0x00);

    /* BIOS variables in RAM bank 0 that GameModeLaunch / FindGame set: the
       write guard of FM_WRT_EX reads GameLastBlock, BaseTimerIsr BatteryCheck. */
    vmu->ram[0][V_GAME_LAST_BLK] = (vmue_u8)(blocks ? blocks - 1 : 0);
    vmu->ram[0][V_BATTERY_CHECK] = 0x00;

    sfr_write(vmu, SFR_SP, SP_START);
    vmu->sfr[SFR_PSW] |= PSW_RAMBK0;                /* application RAM bank */
    vmu->sfr[SFR_EXT] ^= EXT_FLASH0;                /* not1 ext,0 */
    vmu->bank = (vmue_u8)ext_to_bank(vmu->sfr[SFR_EXT]);
    vmu->pc = 0;
}

static vmue_u8 bcd2(int v)                 /* two BCD digits */
{
    return (vmue_u8)(((v / 10) % 10) << 4 | (v % 10));
}

static void wr16(vmue_u8 *p, vmue_u16 v)
{
    p[0] = (vmue_u8)(v & 0xFF);
    p[1] = (vmue_u8)(v >> 8);
}

void vmue_format_flash(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second)
{
    /* the layout DreamPotato's FileSystem.InitializeFileSystem() writes (see vmu.h) */
    vmue_u8 *root = &vmu->flash[VMUE_ROOT_BLOCK * VMUE_BLOCK_SIZE];
    vmue_u8 *fat = &vmu->flash[VMUE_FAT_BLOCK * VMUE_BLOCK_SIZE];
    const int dir_first = VMUE_DIR_LAST - VMUE_DIR_BLOCKS + 1;   /* 241 */
    vmue_u8 *date = root + VMUE_ROOT_DATE;
    vmue_u32 i;
    int b;

    for (i = 0; i < VMUE_FLASH_SIZE; i++)
        vmu->flash[i] = 0x00;
    for (i = 0; i < VMUE_FORMATTED_LEN; i++)
        root[i] = VMUE_FORMATTED;
    root[VMUE_ROOT_COLOR] = 0x01;                   /* custom colour: */
    root[VMUE_ROOT_COLOR + 1] = 0xFF;               /* B */
    root[VMUE_ROOT_COLOR + 2] = 0xFF;               /* G */
    root[VMUE_ROOT_COLOR + 3] = 0xFF;               /* R */
    root[VMUE_ROOT_COLOR + 4] = 0x64;               /* A */
    date[0] = bcd2(year / 100); date[1] = bcd2(year % 100);
    date[2] = bcd2(month); date[3] = bcd2(day);
    date[4] = bcd2(hour); date[5] = bcd2(minute); date[6] = bcd2(second);
    date[7] = 0;                                    /* day of the week, unused */
    wr16(root + VMUE_ROOT_LAST_BLOCK, VMUE_ROOT_BLOCK);
    wr16(root + VMUE_ROOT_PARTITION, 0);
    wr16(root + VMUE_ROOT_SELF, VMUE_ROOT_BLOCK);
    wr16(root + VMUE_ROOT_FAT, VMUE_FAT_BLOCK);
    wr16(root + VMUE_ROOT_FAT_SIZE, 1);
    wr16(root + VMUE_ROOT_DIR, VMUE_DIR_LAST);
    wr16(root + VMUE_ROOT_DIR_SIZE, VMUE_DIR_BLOCKS);
    root[VMUE_ROOT_ICON] = 0;
    root[VMUE_ROOT_SORT] = 0;
    wr16(root + VMUE_ROOT_HIDDEN, VMUE_USER_BLOCKS);
    wr16(root + VMUE_ROOT_HIDDEN_SIZE, dir_first - VMUE_USER_BLOCKS);   /* 41: 200..240 */
    wr16(root + VMUE_ROOT_GAME, 0);
    wr16(root + VMUE_ROOT_GAME_SIZE, VMUE_GAME_BLOCKS);

    for (b = 0; b < VMUE_BLOCKS; b++)
        wr16(fat + 2 * b, VMUE_FAT_FREE);
    wr16(fat + 2 * VMUE_ROOT_BLOCK, VMUE_FAT_END);  /* root: one block */
    wr16(fat + 2 * VMUE_FAT_BLOCK, VMUE_FAT_END);   /* FAT: one block */
    for (b = VMUE_DIR_LAST; b > dir_first; b--)
        wr16(fat + 2 * b, (vmue_u16)(b - 1));       /* directory, from its last block down */
    wr16(fat + 2 * dir_first, VMUE_FAT_END);
}

int vmue_boot_bios(vmue_state *vmu)
{
    if (!vmu->rom)
        return -1;
    vmue_reset(vmu);                                /* PC 0 in the BIOS */
    vmu->bios_menu = 1;
    vmu->flash_writes = 0;
    return 0;
}

int vmue_load_game(vmue_state *vmu, const vmue_u8 *vms, vmue_u32 size)
{
    vmue_u32 i;
    if (size > VMUE_GAME_AREA)
        return -1;
    for (i = 0; i < VMUE_FLASH_SIZE; i++)
        vmu->flash[i] = 0x00;
    for (i = 0; i < size; i++)
        vmu->flash[i] = vms[i];
    vmue_reset(vmu);
    vmue_set_date(vmu, 2000, 1, 1, 0, 0, 0);
    boot_like_bios(vmu, size);
    return 0;
}

static vmue_u8 bcd(int v)
{
    return (vmue_u8)(((v / 10) << 4) | (v % 10));
}

void vmue_set_date(vmue_state *vmu, int year, int month, int day, int hour, int minute, int second)
{
    vmue_u8 *r = vmu->ram[0];
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    r[V_DATE_BCD + 0] = bcd(year / 100 % 100);
    r[V_DATE_BCD + 1] = bcd(year % 100);
    r[V_DATE_BCD + 2] = bcd(month);
    r[V_DATE_BCD + 3] = bcd(day);
    r[V_DATE_BCD + 4] = bcd(hour);
    r[V_DATE_BCD + 5] = bcd(minute);
    r[V_DATE_BCD + 6] = bcd(second);
    r[V_YEAR_HI] = (vmue_u8)(year >> 8);
    r[V_YEAR_LO] = (vmue_u8)year;
    r[V_MONTH] = (vmue_u8)month;
    r[V_DAY] = (vmue_u8)day;
    r[V_HOUR] = (vmue_u8)hour;
    r[V_MINUTE] = (vmue_u8)minute;
    r[V_SECOND] = (vmue_u8)second;
    r[V_HALF_SECOND] = 0;
    r[V_LEAP_YEAR] = (vmue_u8)leap;
    r[V_YEAR_DIV4_HI] = (vmue_u8)((year / 4) >> 8);  /* UpdateLeapYear */
    r[V_YEAR_DIV4_LO] = (vmue_u8)(year / 4);
    r[V_DATE_SET] = V_DATE_IS_SET;
}

/* ------------------------------------------------------------------ */
/* Host I/O                                                            */
/* ------------------------------------------------------------------ */

void vmue_set_buttons(vmue_state *vmu, vmue_u8 pressed)
{
    vmue_u8 raw = (vmue_u8)~pressed;
    vmue_u8 p3int = vmu->sfr[SFR_P3INT];
    vmu->buttons = pressed;
    if (p3int & P3INT_IE)
    {
        vmue_u8 old = vmu->sfr[SFR_P3];
        if (!(p3int & P3INT_CONT) && (old & raw) != old)
            p3int |= P3INT_FLAG;                    /* a button went down */
        vmu->sfr[SFR_P3INT] = p3int;
    }
    vmu->sfr[SFR_P3] = raw;
}

void vmue_get_lcd(const vmue_state *vmu, vmue_u8 out[VMUE_LCD_BYTES])
{
    int b, left, right, i = 0;
    if (!(vmu->sfr[SFR_VCCR] & VCCR_LCD_ON))
    {
        for (i = 0; i < VMUE_LCD_BYTES; i++)
            out[i] = 0;
        return;
    }
    for (b = 0; b < 2; b++)
        for (left = 0; left < VMUE_XRAM_SIZE; left += XRAM_LINE)
            for (right = 0; right < XRAM_LINE_USED; right++)
                out[i++] = vmu->xram[b][left | right];
}

vmue_u8 vmue_get_icons(const vmue_state *vmu)
{
    const vmue_u8 *ic = vmu->xram[XBNK_ICONS];
    if (!(vmu->sfr[SFR_VCCR] & VCCR_LCD_ON))
        return 0;
    return (vmue_u8)((ic[XICON_FILE] & VMUE_ICON_FILE) | (ic[XICON_GAME] & VMUE_ICON_GAME)
                  | (ic[XICON_CLOCK] & VMUE_ICON_CLOCK) | (ic[XICON_FLASH] & VMUE_ICON_FLASH));
}
