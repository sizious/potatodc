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
    if (size < 32 + 512 || (size - 32) % 4 != 0)
        return 0;
    if (data[0] != 0x33 && data[0] != 0xCC)
        return 0;
    blocks = (vmue_u32)data[0x18] | ((vmue_u32)data[0x19] << 8);
    return blocks >= 1 && blocks <= 200 && 32 + blocks * 512 <= size + 511;
}

int vmue_dci_decode(const vmue_u8 *dci, vmue_u32 size, vmue_u8 *vms, vmue_u32 vms_max,
                    vmue_u32 *vms_size, vmue_dci_info *info)
{
    vmue_u32 n, i;
    int k;

    if (!vmue_is_dci(dci, size))
        return -1;
    n = ((vmue_u32)dci[0x18] | ((vmue_u32)dci[0x19] << 8)) * 512;
    if (n > size - 32)
        n = size - 32;                      /* truncated dump: extract available bytes */
    n &= ~3UL;
    if (n > vms_max)
        return -1;
    for (i = 0; i < n; i += 4)
    {
        vms[i]     = dci[32 + i + 3];
        vms[i + 1] = dci[32 + i + 2];
        vms[i + 2] = dci[32 + i + 1];
        vms[i + 3] = dci[32 + i];
    }
    if (vms_size)
        *vms_size = n;
    if (info)
    {
        info->type = dci[0x00];
        info->copy_protect = dci[0x01];
        for (k = 0; k < 12; k++)
            info->name[k] = (char)dci[0x04 + k];
        info->name[12] = 0;
        for (k = 11; k >= 0 && (info->name[k] == ' ' || info->name[k] == 0); k--)
            info->name[k] = 0;
        info->blocks = (vmue_u16)(dci[0x18] | (dci[0x19] << 8));
        info->header_block = (vmue_u16)(dci[0x1A] | (dci[0x1B] << 8));
    }
    return 0;
}
