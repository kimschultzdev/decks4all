/* decks4all: 32-bit wrapping arithmetic for the ALAC decoder.
 *
 * Apple's code relies on int32_t adds, multiplies and left shifts wrapping
 * around. In C that is undefined (a damaged frame overflows them, and any
 * negative sample is shifted left), so the arithmetic goes through uint32_t:
 * identical results on every compiler that wraps, defined everywhere. */
#ifndef ALAC_WRAP_H
#define ALAC_WRAP_H
#include <stdint.h>

#define ADDW(a, b)  ((int32_t)((uint32_t)(a) + (uint32_t)(b)))
#define SUBW(a, b)  ((int32_t)((uint32_t)(a) - (uint32_t)(b)))
#define MULW(a, b)  ((int32_t)((uint32_t)(a) * (uint32_t)(b)))
#define SHLW(a, s)  ((int32_t)((uint32_t)(a) << (s)))
/* sign-extend the low (32 - s) bits */
#define SEXT(a, s)  (SHLW(a, s) >> (s))

#endif
