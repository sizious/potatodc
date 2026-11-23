/*
 * vmu_dci.c - Converts DCI files (Nexus memory card dumps) to VMS.
 *
 * A DCI file consists of a 32-byte VMU directory entry followed by raw data
 * blocks, where each group of 4 bytes is stored in reverse byte order
 * (due to 32-bit word byte-swapping during the original dump):
 *
 *   +$00  type: $33 data, $CC game       +$01  copy protection ($FF = protected)
 *   +$02  first block (16-bit LE)        +$04  filename, 12 characters
 *   +$10  timestamp, 8 BCD bytes         +$18  size in blocks (16-bit LE)
 *   +$1A  header offset in blocks        +$1C  unused
 */
#include "vmu.h"

int vmue_is_dci(const vmue_u8 *data, vmue_u32 size)
{
    vmue_u32 blocks;
    if (size < VMUE_DIRENT_SIZE + VMUE_BLOCK_SIZE || (size - VMUE_DIRENT_SIZE) % 4 != 0)
        return 0;
    if (data[VMUE_DIRENT_TYPE] != VMUE_FILE_DATA && data[VMUE_DIRENT_TYPE] != VMUE_FILE_GAME)
        return 0;
    blocks = (vmue_u32)data[VMUE_DIRENT_BLOCKS] | ((vmue_u32)data[VMUE_DIRENT_BLOCKS + 1] << 8);
    return blocks >= 1 && blocks <= VMUE_USER_BLOCKS
        && VMUE_DIRENT_SIZE + blocks * VMUE_BLOCK_SIZE <= size + VMUE_BLOCK_SIZE - 1;
}

int vmue_dci_decode(const vmue_u8 *dci, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                    vmue_u32 *vms_size, vmue_dci_info *info)
{
    vmue_u32 n, i;
    int k;

    if (!vmue_is_dci(dci, size))
        return -1;
    n = ((vmue_u32)dci[VMUE_DIRENT_BLOCKS] | ((vmue_u32)dci[VMUE_DIRENT_BLOCKS + 1] << 8)) * VMUE_BLOCK_SIZE;
    if (n > size - VMUE_DIRENT_SIZE)
        n = size - VMUE_DIRENT_SIZE;                      /* truncated dump: extract available bytes */
    n &= ~3UL;
    if (n > vms_max)
        return -1;
    for (i = 0; i < n; i += 4)
    {
        vms[i]     = dci[VMUE_DIRENT_SIZE + i + 3];   /* each 4-byte group reversed */
        vms[i + 1] = dci[VMUE_DIRENT_SIZE + i + 2];
        vms[i + 2] = dci[VMUE_DIRENT_SIZE + i + 1];
        vms[i + 3] = dci[VMUE_DIRENT_SIZE + i];
    }
    if (vms_size)
        *vms_size = n;
    if (info)
    {
        info->type = dci[VMUE_DIRENT_TYPE];
        info->copy_protect = dci[VMUE_DIRENT_COPY];
        for (k = 0; k < VMUE_NAME_LEN; k++)
            info->name[k] = (char)dci[VMUE_DIRENT_NAME + k];
        info->name[VMUE_NAME_LEN] = 0;
        for (k = VMUE_NAME_LEN - 1; k >= 0 && (info->name[k] == ' ' || info->name[k] == 0); k--)
            info->name[k] = 0;
        info->blocks = (vmue_u16)(dci[VMUE_DIRENT_BLOCKS] | (dci[VMUE_DIRENT_BLOCKS + 1] << 8));
        info->header_block = (vmue_u16)(dci[VMUE_DIRENT_HEADER] | (dci[VMUE_DIRENT_HEADER + 1] << 8));
    }
    return 0;
}
