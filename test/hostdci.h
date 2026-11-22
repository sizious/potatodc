/* hostdci.h - PC tools helper: converts .DCI or .VMU files into VMS format in place. */
#ifndef HOSTDCI_H
#define HOSTDCI_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/vmu.h"

/* If filename ends in .dci or .vmu, decodes buf (size bytes) in place; returns new size,
   the original size for other formats, or 0 if parsing fails. */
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
