/* math.h — FREESTANDING SHIM, not the computer's real math.h.
 *
 * Same idea as stdio.h in this directory: the generated C asks for
 * <math.h>, gcc finds this file first, and the functions it declares
 * (trunc, fabs) are the two-line versions in krt.c. See README.md.
 */
#ifndef KRT_MATH_H
#define KRT_MATH_H
#include "krt.h"
#endif
