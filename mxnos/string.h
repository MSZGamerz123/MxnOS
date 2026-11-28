/* string.h — FREESTANDING SHIM, not the computer's real string.h.
 *
 * Same idea as stdio.h in this directory: the generated C asks for
 * <string.h>, gcc finds this file first, and the functions it
 * declares (strlen, strcpy, strcmp, memcpy, memset, strdup) are
 * the small hand-written ones in krt.c. See README.md.
 */
#ifndef KRT_STRING_H
#define KRT_STRING_H
#include "krt.h"
#endif
