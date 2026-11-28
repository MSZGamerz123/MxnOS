/* stdio.h — FREESTANDING SHIM, not the computer's real stdio.h.
 *
 * The KIRO compiler's generated C says #include <stdio.h>. When the
 * kernel is built, gcc finds THIS file first (build.sh uses -I.),
 * so the generated C gets our declarations instead of the real ones.
 * Everything declared here is implemented from scratch in krt.c —
 * printf writes to the VGA screen, not to a terminal.
 * See README.md for the full story.
 */
#ifndef KRT_STDIO_H
#define KRT_STDIO_H
#include "krt.h"
#endif
