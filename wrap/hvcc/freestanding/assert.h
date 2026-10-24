/*
 * See stdlib.h in this directory.  Heavy's assertions are compiled out: a
 * freestanding module has no stderr to print to and no exit to take.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_FREESTANDING_ASSERT_H
#define TS_FREESTANDING_ASSERT_H

#define assert(e) ((void)0)

#endif /* TS_FREESTANDING_ASSERT_H */
