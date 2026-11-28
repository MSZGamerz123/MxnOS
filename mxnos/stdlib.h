/* stdlib.h — FREESTANDING SHIM, not the computer's real stdlib.h.
 *
 * Same idea as stdio.h in this directory: the generated C asks for
 * <stdlib.h>, gcc finds this file first, and the functions it
 * declares (malloc, free, exit, strtod) are the ones in krt.c —
 * a bump allocator over a fixed heap, and exit() halting the CPU.
 * See README.md for the full story.
 */
#ifndef KRT_STDLIB_H
#define KRT_STDLIB_H
#include "krt.h"
#endif
