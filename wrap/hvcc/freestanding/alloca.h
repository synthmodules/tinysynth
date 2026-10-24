/*
 * See stdlib.h in this directory.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_FREESTANDING_ALLOCA_H
#define TS_FREESTANDING_ALLOCA_H

#define alloca(n) __builtin_alloca(n)

#endif /* TS_FREESTANDING_ALLOCA_H */
