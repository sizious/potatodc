/*
 * vmu_image.c - .VMU files: complete VMU flash dumps (128 KB, 256 blocks of 512
 * bytes), dumped from physical cards or saved by emulators. Embedded games are
 * discovered by parsing the standard VMU filesystem:
 *
 *   root block  formatted (16 x VMUE_FORMATTED), where the FAT and the directory are
 *   FAT         one 16-bit entry per block: the next block, or VMUE_FAT_END
 *   directory   32-byte entries, read from its last block down; the game's
 *               has the type VMUE_FILE_GAME
 * (the layout and field names are in vmu.h)
 */
#include "vmu.h"

#define BLK VMUE_BLOCK_SIZE

/* vmue_looks_like_game(): the instructions a vector slot starts with */
#define OP_BR        0x01
#define OP_BRF       0x11
#define OP_JMPF      0x21
#define OP_JMP_FIRST 0x28   /* JMP a12: 0x28-0x2F (the a12 bits 8-10 in the opcode) */
#define OP_JMP_LAST  0x2F
#define OP_RET       0xA0
#define OP_RETI      0xB0

/* VMS header text: ASCII, or half-width katakana (JIS X 0201) */
#define CH_SPACE     0x20
#define CH_ASCII_END 0x7E
#define CH_KANA_FIRST 0xA1
#define CH_KANA_LAST 0xDF

static vmue_u16 rd16(const vmue_u8 *p)
{
    return (vmue_u16)(p[0] | (p[1] << 8));
}

int vmue_vmu_extract_game(const vmue_u8 *img, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                          vmue_u32 *vms_size, vmue_dci_info *info)
{
    const vmue_u8 *root, *fat, *e = 0;
    vmue_u16 dir_last, dir_n, b, blocks, i;
    vmue_u32 n = 0;
    int k;

    if (size != VMUE_FLASH_SIZE)
        return -1;
    root = img + (vmue_u32)VMUE_ROOT_BLOCK * BLK;
    for (k = 0; k < VMUE_FORMATTED_LEN; k++)
        if (root[k] != VMUE_FORMATTED)
            return -1;                       /* not formatted */
    fat = img + (vmue_u32)rd16(root + VMUE_ROOT_FAT) * BLK;
    dir_last = rd16(root + VMUE_ROOT_DIR);
    dir_n = rd16(root + VMUE_ROOT_DIR_SIZE);
    if (rd16(root + VMUE_ROOT_FAT) >= VMUE_BLOCKS || dir_last >= VMUE_BLOCKS || dir_n > dir_last + 1)
        return -1;

    /* Game directory record */
    for (b = 0; b < dir_n && !e; b++)
        for (k = 0; k < BLK / VMUE_DIRENT_SIZE; k++)
        {
            const vmue_u8 *d = img + (vmue_u32)(dir_last - b) * BLK + k * VMUE_DIRENT_SIZE;
            if (d[VMUE_DIRENT_TYPE] == VMUE_FILE_GAME)
            {
                e = d;
                break;
            }
        }
    if (!e)
        return -2;                           /* no executable game found in this image */

    /* Traverse FAT chain (games normally occupy contiguous blocks 0..n-1) */
    blocks = rd16(e + VMUE_DIRENT_BLOCKS);
    b = rd16(e + VMUE_DIRENT_FIRST);
    for (i = 0; i < blocks; i++)
    {
        if (b >= VMUE_BLOCKS || n + BLK > vms_max)
            return -1;
        for (k = 0; k < BLK; k++)
            vms[n + k] = img[(vmue_u32)b * BLK + k];
        n += BLK;
        b = rd16(fat + 2 * b);
        if (b == VMUE_FAT_END)
            break;
    }
    if (vms_size)
        *vms_size = n;
    if (info)
    {
        info->type = e[VMUE_DIRENT_TYPE];
        info->copy_protect = e[VMUE_DIRENT_COPY];
        for (k = 0; k < VMUE_NAME_LEN; k++)
            info->name[k] = (char)e[VMUE_DIRENT_NAME + k];
        info->name[VMUE_NAME_LEN] = 0;
        for (k = VMUE_NAME_LEN - 1; k >= 0 && (info->name[k] == ' ' || info->name[k] == 0); k--)
            info->name[k] = 0;
        info->blocks = (vmue_u16)(n / BLK);
        info->header_block = rd16(e + VMUE_DIRENT_HEADER);
    }
    return 0;
}

/* Header text: ASCII or half-width katakana (Japanese titles), and from the
   first NUL on only padding. Needs at least one character. */
static int header_text(const vmue_u8 *p, int n, int min_chars)
{
    int i, chars = 0, ended = 0;
    for (i = 0; i < n; i++)
    {
        vmue_u8 c = p[i];
        if (c == 0x00) { ended = 1; continue; }
        if (ended && c != CH_SPACE) return 0;
        if ((c >= CH_SPACE && c <= CH_ASCII_END) || (c >= CH_KANA_FIRST && c <= CH_KANA_LAST))
        {
            if (c != CH_SPACE) chars++;
        }
        else return 0;
    }
    return chars >= min_chars;
}

/*
 * A game VMS starts with the interrupt vector table (jumps at $00, $03, $0B,
 * ..., $4B) and has its header at $200; a data VMS starts with the header.
 * Game if most vector slots hold a jump (101 of 103 files tested), or if it
 * starts with code and has a header at $200 (small programs such as Snaky
 * that leave most vectors empty).
 */
int vmue_looks_like_game(const vmue_u8 *d, vmue_u32 n)
{
    int a, jumps = 0;
    if (n < VMUE_GAME_HEADER + VMUE_HEADER_SIZE)
        return 0;
    for (a = 0; a <= VEC_P3; a = a ? a + 8 : VEC_INT0)   /* each vector slot */
    {
        vmue_u8 op = d[a];
        if (op == OP_JMPF || op == OP_BR || op == OP_BRF || op == OP_RET || op == OP_RETI
            || (op >= OP_JMP_FIRST && op <= OP_JMP_LAST))
            jumps++;
    }
    if (jumps >= 8)
        return 1;
    return !header_text(d, 16, 4) && header_text(d + VMUE_GAME_HEADER, 16, 1);   /* 4: not two stray bytes of code */
}
