/* hostdci.h - PC tools: turn a .DCI or .VMU file just read into VMS bytes, in place. */
#ifndef HOSTDCI_H
#define HOSTDCI_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/vmu.h"

/* If name ends in .dci / .vmu, decode buf (size bytes) in place; returns the new size,
   or the old one for any other file, or 0 if the DCI is broken. */
static vmue_u32 host_dci_to_vms(const char *name, vmue_u8 *buf, vmue_u32 size)
{
    size_t n = strlen(name);
    vmue_u8 *tmp;
    vmue_u32 out = 0;
    int vmu;
    if (n < 4 || name[n - 4] != '.')
        return size;
    vmu = tolower((unsigned char)name[n - 3]) == 'v' && tolower((unsigned char)name[n - 2]) == 'm'
          && tolower((unsigned char)name[n - 1]) == 'u';
    if (!vmu && (tolower((unsigned char)name[n - 3]) != 'd' || tolower((unsigned char)name[n - 2]) != 'c'
                 || tolower((unsigned char)name[n - 1]) != 'i'))
        return size;
    tmp = (vmue_u8 *)malloc(size);
    if (!tmp || (vmu ? vmue_vmu_extract_game(buf, size, tmp, size, &out, NULL)
                     : vmue_dci_decode(buf, size, tmp, size, &out, NULL)) != 0)
        out = 0;
    else
        memcpy(buf, tmp, out);
    free(tmp);
    return out;
}

#endif
