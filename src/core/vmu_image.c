/*
 * vmu_image.c - .VMU files: complete VMU flash dumps (128 KB, 256 blocks of 512
 * bytes), dumped from physical cards or saved by emulators. Embedded games are
 * discovered by parsing the standard VMU filesystem:
 *
 *   block 255  root block: 16 x $55 (formatting check), $46 FAT block pointer,
 *              $4A directory last block, $4C directory size in blocks
 *   FAT        one 16-bit entry per block: next block, $FFFA end, $FFFC free
 *   directory  32-byte records read downward from last block: +$00 file type
 *              ($CC game, $33 data), +$01 copy protection, +$02 first block,
 *              +$04 filename (12 chars), +$18 size in blocks, +$1A header offset
 */
#include "vmu.h"

#define BLK VMUE_BLOCK_SIZE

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
    for (k = 0; k < 16; k++)
        if (root[k] != VMUE_FORMATTED)
            return -1;                       /* not formatted */
    fat = img + (vmue_u32)rd16(root + 0x46) * BLK;
    dir_last = rd16(root + 0x4A);
    dir_n = rd16(root + 0x4C);
    if (rd16(root + 0x46) > 255 || dir_last > 255 || dir_n > dir_last + 1)
        return -1;

    /* Game directory record */
    for (b = 0; b < dir_n && !e; b++)
        for (k = 0; k < BLK / 32; k++)
        {
            const vmue_u8 *d = img + (vmue_u32)(dir_last - b) * BLK + k * 32;
            if (d[0] == 0xCC)
            {
                e = d;
                break;
            }
        }
    if (!e)
        return -2;                           /* no executable game found in this image */

    /* Traverse FAT chain (games normally occupy contiguous blocks 0..n-1) */
    blocks = rd16(e + 0x18);
    b = rd16(e + 0x02);
    for (i = 0; i < blocks; i++)
    {
        if (b > 255 || n + BLK > vms_max)
            return -1;
        for (k = 0; k < BLK; k++)
            vms[n + k] = img[(vmue_u32)b * BLK + k];
        n += BLK;
        b = rd16(fat + 2 * b);
        if (b == 0xFFFA)
            break;
    }
    if (vms_size)
        *vms_size = n;
    if (info)
    {
        info->type = e[0x00];
        info->copy_protect = e[0x01];
        for (k = 0; k < 12; k++)
            info->name[k] = (char)e[0x04 + k];
        info->name[12] = 0;
        for (k = 11; k >= 0 && (info->name[k] == ' ' || info->name[k] == 0); k--)
            info->name[k] = 0;
        info->blocks = (vmue_u16)(n / BLK);
        info->header_block = rd16(e + 0x1A);
    }
    return 0;
}
