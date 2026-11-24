/*
 * vmutrace.c - run a VMS headless and report what it uses: instructions,
 * SFRs (with written values), stack depth, clock modes, odd memory accesses.
 * Build with -DVMUE_TRACE.
 *
 *   vmutrace file.vms [seconds]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/vmu.h"
#include "hostdci.h"
#include "testcfg.h"

#define BIOS_CALLS      VMUE_BIOS_FM_WRT_EX  /* the BIOS services: $100-$1FF */
#define BIOS_CALLS_END  0x200

static vmue_state g_vmu;

static unsigned long op_count[256];
static unsigned char pc_seen[VMUE_ROM_SIZE];   /* the 64 KB code space */
static unsigned long sfr_r[VMUE_SFR_COUNT], sfr_w[VMUE_SFR_COUNT];
static unsigned char sfr_vals[VMUE_SFR_COUNT][256];
static unsigned long xram_gap_r, xram_gap_w, xbnk_bad;
static int sp_min = VMUE_RAM_SIZE - 1, sp_max = 0;   /* SP: a RAM address */
static vmue_u32 vms_size;
static unsigned long exec_past_end, exec_bank1, exec_rom;
static unsigned long rom_entry[BIOS_CALLS_END]; /* BIOS entry points reached (ROM bank) */
static vmue_u8 g_bios[VMUE_ROM_SIZE];

#define S(n) { SFR_##n, #n }

static const char *sfr_name(int a)
{
    static const struct { int a; const char *n; } t[] = {
        S(ACC),S(PSW),S(B),S(C),S(TRL),S(TRH),S(SP),S(PCON),S(IE),S(IP),S(EXT),S(OCR),
        S(T0CNT),S(T0PRR),S(T0L),S(T0LR),S(T0H),S(T0HR),S(T1CNT),S(T1LC),S(T1L),S(T1HC),S(T1H),
        S(MCR),S(STAD),S(CNR),S(TDR),S(XBNK),S(VCCR),S(SCON0),S(SBUF0),S(SBR),S(SCON1),S(SBUF1),
        S(P1),S(P1DDR),S(P1FCR),S(P3),S(P3DDR),S(P3INT),S(FPR),S(P7),S(I01CR),S(I23CR),S(ISL),
        {0x60,"VSEL?60"},{0x61,"MPLSTA"},{0x62,"MPLRST"},         /* not emulated: no SFR_* */
        S(VSEL),S(VRMAD1),S(VRMAD2),S(VTRBF),{0x67,"VLREG"},S(BTCR),{-1,0} };
    int i;
    for (i = 0; t[i].n; i++) if (t[i].a == a) return t[i].n;
    return 0;
}

static const char *op_name(int b)
{
    int lo = b & 0xF, hi = b & 0xF0;
    if (lo >= 8)
    {
        switch (b & 0xE0)
        {
        case 0x00: return "CALL";  case 0x20: return "JMP";   case 0x40: return "BPC";
        case 0x60: return "BP";    case 0x80: return "BN";    case 0xA0: return "NOT1";
        case 0xC0: return "CLR1";  default:   return "SET1";
        }
    }
    switch (b)
    {
    case 0x00: return "NOP";  case 0x01: return "BR";   case 0x10: return "CALLR"; case 0x11: return "BRF";
    case 0x20: return "CALLF";case 0x21: return "JMPF"; case 0x30: return "MUL";   case 0x40: return "DIV";
    case 0x50: return "LDF";  case 0x51: return "STF";  case 0x60: case 0x61: return "PUSH";
    case 0x70: case 0x71: return "POP"; case 0x80: return "BZ"; case 0x90: return "BNZ";
    case 0xA0: return "RET";  case 0xB0: return "RETI"; case 0xC0: return "ROR";   case 0xC1: return "LDC";
    case 0xD0: return "RORC"; case 0xE0: return "ROL";  case 0xF0: return "ROLC";
    }
    switch (hi)
    {
    case 0x00: return "LD";   case 0x10: return "ST";   case 0x20: return "MOV";  case 0x30: return "BE";
    case 0x40: return "BNE";  case 0x50: return "DBNZ"; case 0x60: return "INC";  case 0x70: return "DEC";
    case 0x80: return "ADD";  case 0x90: return "ADDC"; case 0xA0: return "SUB";  case 0xB0: return "SUBC";
    case 0xC0: return "XCH";  case 0xD0: return "OR";   case 0xE0: return "AND";  default:   return "XOR";
    }
}

void vmue_trace_mem(vmue_state *vmu, vmue_u16 addr, vmue_u8 value, int is_write)
{
    if (addr >= VMUE_SFR_BASE && addr < VMUE_XRAM_BASE)
    {
        int a = addr - VMUE_SFR_BASE;
        if (is_write) { sfr_w[a]++; sfr_vals[a][value] = 1; }
        else sfr_r[a]++;
    }
    else if (addr >= VMUE_XRAM_BASE)
    {
        int x = vmu->sfr[SFR_XBNK];
        if (x > XBNK_ICONS) xbnk_bad++;
        else if (x < XBNK_ICONS && ((addr - VMUE_XRAM_BASE) & (XRAM_LINE - 1)) >= XRAM_LINE_USED) { if (is_write) xram_gap_w++; else xram_gap_r++; }
    }
}

void vmue_trace_exec(vmue_state *vmu, vmue_u16 pc, vmue_u8 b0, vmue_u8 b1, vmue_u8 b2)
{
    int sp = vmu->sfr[SFR_SP];
    (void)b1; (void)b2;
    op_count[b0]++;
    if (vmu->bank == VMUE_BANK_FLASH0) { pc_seen[pc] = 1; if (pc >= vms_size) exec_past_end++; }
    else if (vmu->bank == VMUE_BANK_FLASH1) exec_bank1++;
    else { exec_rom++; if (pc < BIOS_CALLS_END && pc >= BIOS_CALLS) rom_entry[pc]++; }
    if (sp < sp_min) sp_min = sp;
    if (sp > sp_max) sp_max = sp;
}

int main(int argc, char **argv)
{
    FILE *f;
    static unsigned char buf[VMUE_FLASH_SIZE];     /* room for a 64 KB game as DCI (+32) */
    double secs = 60;
    long frames, i;
    vmue_u32 frac = 0;
    unsigned long per_name_total;
    int b, a, v, n;

    if (argc < 2) { fprintf(stderr, "usage: vmutrace file.vms [seconds]\n"); return 2; }
    if (argc > 2) secs = atof(argv[2]);
    f = fopen(argv[1], "rb");
    if (!f) return 1;
    vms_size = (vmue_u32)fread(buf, 1, sizeof buf, f);
    fclose(f);

    {
        /* VMU_BIOS=dump.bin: run with an official BIOS */
        const char *bp = getenv("VMU_BIOS");
        FILE *bf = bp ? fopen(bp, "rb") : NULL;
        int ok = bf && fread(g_bios, 1, sizeof g_bios, bf) == sizeof g_bios;
        if (bf) fclose(bf);
        vmue_init(&g_vmu, ok ? g_bios : 0);
        if (ok) printf("bios: %s\n", bp);
    }
    vms_size = host_dci_to_vms(argv[1], buf, vms_size);
    vmue_load_game(&g_vmu, buf, vms_size);
    frames = (long)(secs * TEST_FPS);
    for (i = 0; i < frames && g_vmu.status == VMUE_RUNNING; i++)
    {
        vmue_run(&g_vmu, test_frame_ticks(&frac));
    }

    printf("== %s, %.0f s, status %d\n", argv[1], i / (double)TEST_FPS, g_vmu.status);
    {
        int e, any = 0;
        for (e = BIOS_CALLS; e < BIOS_CALLS_END; e++)
            if (rom_entry[e] && (e & 7) == 0)
            {
                printf("%sBIOS $%04X x%lu", any ? ", " : "ROM entries reached: ", e, rom_entry[e]);
                any = 1;
            }
        if (any) printf("\n");
    }
    printf("instructions:");
    {
        /* merge by mnemonic */
        static const char *names[64]; static unsigned long cnt[64]; int nn = 0, k;
        for (b = 0; b < 256; b++)
        {
            const char *nm = op_name(b);
            if (!op_count[b]) continue;
            for (k = 0; k < nn && strcmp(names[k], nm); k++) {}
            if (k == nn) { names[nn] = nm; cnt[nn++] = 0; }
            cnt[k] += op_count[b];
        }
        for (k = 0, per_name_total = 0; k < nn; k++) printf(" %s:%lu", names[k], cnt[k]);
        printf("\n");
    }
    for (b = 0, n = 0; b < VMUE_ROM_SIZE; b++) n += pc_seen[b];
    printf("distinct PCs run: %d (file %lu bytes), past end of file: %lu, bank1: %lu, ROM(HLE): %lu\n",
           n, (unsigned long)vms_size, exec_past_end, exec_bank1, exec_rom);
    printf("stack SP range: %02X-%02X\n", sp_min, sp_max);
    printf("XRAM gap reads %lu writes %lu, bad XBNK accesses %lu\n", xram_gap_r, xram_gap_w, xbnk_bad);
    if (argc > 5)   /* linear sweep start..end instead of executed PCs */
    {
        long s = strtol(argv[4], 0, 16), e = strtol(argv[5], 0, 16), p = s;
        memset(pc_seen, 0, sizeof pc_seen);
        while (p <= e) { int b0 = buf[p], lo = b0 & 0xF, sz;
            pc_seen[p] = 1;
            if (b0 == 0x20 || b0 == 0x21 || b0 == 0x10 || b0 == 0x11) sz = 3;
            else if (lo >= 8) sz = ((b0 & 0xE0) >= 0x40 && (b0 & 0xE0) <= 0x80) ? 3 : 2;
            else if (lo == 0) sz = (b0 == 0x01 || b0 == 0x80 || b0 == 0x90 || b0 == 0x60 || b0 == 0x70) ? 2 : 1;
            else if (b0 == 0x01 || b0 == 0x61 || b0 == 0x71) sz = 2;
            else if (b0 == 0x51 || b0 == 0xC1) sz = 1;
            else { int m = lo & 7, row = b0 & 0xF0;
                if (row == 0x20) sz = m < 4 ? 3 : 2; else if (row == 0x30 || row == 0x40) sz = 3;
                else if (row == 0x50) sz = m < 4 ? 3 : 2; else sz = m < 4 ? 2 : 1; }
            p += sz; }
    }
    if (argc > 3)   /* listing */
    {
        int pc;
        for (pc = 0; pc < VMUE_ROM_SIZE; pc++)
        {
            int b0, b1, b2, lo, d9, size = 2;
            char ops[64];
            const char *nm;
            if (!pc_seen[pc]) continue;
            b0 = buf[pc]; b1 = buf[(pc + 1) & 0xFFFF]; b2 = buf[(pc + 2) & 0xFFFF];
            lo = b0 & 0xF; nm = op_name(b0); ops[0] = 0;
            if (lo >= 8 && (b0 & 0xE0) != 0 && (b0 & 0xE0) != 0x20)
            {
                const char *s;
                d9 = ((b0 & 0x10) << 4) | b1;
                s = d9 >= VMUE_SFR_BASE ? sfr_name(d9 - VMUE_SFR_BASE) : 0;
                if ((b0 & 0xE0) >= 0x40 && (b0 & 0xE0) <= 0x80)
                {   size = 3; sprintf(ops, "%s%s%03X,%d,%04X", s ? s : "", s ? "/" : "", d9, b0 & 7, (pc + 3 + (signed char)b2) & 0xFFFF); }
                else sprintf(ops, "%s%s%03X,%d", s ? s : "", s ? "/" : "", d9, b0 & 7);
            }
            else if (lo >= 8)
                sprintf(ops, "%04X", ((pc + 2) & 0xF000) | ((((b0 & 0x10) >> 1) | (b0 & 7)) << 8) | b1);
            else if (b0 == 0x21 || b0 == 0x20) { size = 3; sprintf(ops, "%04X", (b1 << 8) | b2); }
            else if (b0 == 0x11 || b0 == 0x10) { size = 3; sprintf(ops, "%04X", (pc + 2 + (b1 | (b2 << 8))) & 0xFFFF); }
            else if (b0 == 0x01 || b0 == 0x80 || b0 == 0x90) sprintf(ops, "%04X", (pc + 2 + (signed char)b1) & 0xFFFF);
            else if ((b0 & 0xF) == 0 || b0 == 0x51 || b0 == 0xC1) { size = 1; if (b0 == 0x60 || b0 == 0x70) { size = 2; } }
            else
            {
                int m = b0 & 7, row = b0 & 0xF0;
                char opnd[24];
                if (m == 1) sprintf(opnd, "#%02X", b1);
                else if (m < 4) { const char *s; d9 = ((b0 & 1) << 8) | b1; s = d9 >= VMUE_SFR_BASE ? sfr_name(d9 - VMUE_SFR_BASE) : 0;
                                  sprintf(opnd, "%s%s%03X", s ? s : "", s ? "/" : "", d9); }
                else { sprintf(opnd, "@R%d", b0 & 3); size = 1; }
                if (row == 0x20) { if (m < 4) { size = 3; sprintf(ops, "#%02X,%s", b2, opnd); } else { size = 2; sprintf(ops, "#%02X,%s", b1, opnd); } }
                else if (row == 0x30 || row == 0x40) { size = 3; sprintf(ops, "%s%s%s,%04X", opnd, m >= 4 ? "," : "", m >= 4 ? "#" : "", (pc + 3 + (signed char)b2) & 0xFFFF);
                                                       if (m >= 4) { char t[8]; sprintf(t, "%02X", b1); strcat(ops, " i="); strcat(ops, t); } }
                else if (row == 0x50) { if (m < 4) { size = 3; sprintf(ops, "%s,%04X", opnd, (pc + 3 + (signed char)b2) & 0xFFFF); } else sprintf(ops, "%s,%04X", opnd, (pc + 2 + (signed char)b1) & 0xFFFF); }
                else strcpy(ops, opnd);
            }
            if (b0 == 0x60 || b0 == 0x61 || b0 == 0x70 || b0 == 0x71)
            { const char *s; d9 = ((b0 & 1) << 8) | b1; s = d9 >= VMUE_SFR_BASE ? sfr_name(d9 - VMUE_SFR_BASE) : 0; sprintf(ops, "%s%s%03X", s ? s : "", s ? "/" : "", d9); }
            printf("%04X  %02X %02X %02X  %-6s %s\n", pc, b0, b1, b2, nm, ops);
            (void)size;
        }
    }
    printf("SFRs (reads/writes, values written):\n");
    for (a = 0; a < VMUE_SFR_COUNT; a++)
    {
        const char *nm;
        if (!sfr_r[a] && !sfr_w[a]) continue;
        nm = sfr_name(a);
        printf("  %03X %-8s r%-9lu w%-9lu", VMUE_SFR_BASE + a, nm ? nm : "**UNDOC**", sfr_r[a], sfr_w[a]);
        if (a != SFR_ACC && a != SFR_PSW && a != SFR_B && a != SFR_C && a != SFR_SP)
            for (v = 0, n = 0; v < 256; v++)
                if (sfr_vals[a][v]) { if (n++ < 10) printf(" %02X", v); }
        printf("\n");
    }
    return 0;
}
