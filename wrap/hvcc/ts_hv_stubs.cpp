/*
 * ts_hv_stubs.cpp - the C++ runtime the generated context would otherwise pull
 * from libstdc++.
 *
 * The context uses placement new and virtual dispatch, and nothing else.  With
 * -fno-exceptions and -fno-threadsafe-statics the only things left are the
 * pure-virtual handler and the sized delete form the compiler emits for a
 * destructor.  The module link is -nostdlib, so they have to exist here.
 *
 * GCC gives operator delete default visibility whatever -fvisibility says, so
 * the module carries four small extra exports next to ts_module().  Nothing
 * looks them up.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#include <stddef.h>

extern "C" __attribute__((visibility("hidden"))) void __cxa_pure_virtual(void) {
    for (;;) { }
}

void operator delete(void *p) noexcept { (void)p; }
void operator delete[](void *p) noexcept { (void)p; }
void operator delete(void *p, size_t n) noexcept { (void)p; (void)n; }
void operator delete[](void *p, size_t n) noexcept { (void)p; (void)n; }
