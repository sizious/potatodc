/* hostdci.h - PC tools: turn a .DCI file just read into VMS bytes, in place. */
#ifndef HOSTDCI_H
#define HOSTDCI_H

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../src/core/vmu.h"

/* If name ends in .dci, decode buf (size bytes) in place; returns the new size,
   or the old one for any other file, or 0 if the DCI is broken. */
static vmue_u32 host_dci_to_vms(const char *name, vmue_u8 *buf, vmue_u32 size)
{
    size_t n = strlen(name);
    vmue_u8 *tmp;
    vmue_u32 out = 0;
    if (n < 4 || name[n - 4] != '.' || tolower((unsigned char)name[n - 3]) != 'd'
        || tolower((unsigned char)name[n - 2]) != 'c' || tolower((unsigned char)name[n - 1]) != 'i')
        return size;
    tmp = (vmue_u8 *)malloc(size);
    if (!tmp || vmue_dci_decode(buf, size, tmp, size, &out, NULL) != 0)
        out = 0;
    else
        memcpy(buf, tmp, out);
    free(tmp);
    return out;
}

#endif
