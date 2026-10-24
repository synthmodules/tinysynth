#pragma once
/*
 * A stand-in for the logue SDK v1's <userosc.h>, for test/v1_test.c only.
 *
 * The real header is the SDK's
 * (logue-sdk/platform/nutekt-digital/inc/userosc.h).  It pulls in osc_api.h,
 * and through it the CMSIS headers and the ARM FPU intrinsics, so it does not
 * compile off an ARM target at all.  wrap/v1/unit.c uses none of that: it
 * takes a note and a fraction out of user_osc_param_t.pitch, passes the six
 * edit parameters straight through, and writes one q31 sample per frame.  So
 * the seven things it needs are stood in here, at the values the SDK gives
 * them, and the unit's own source compiles unmodified against it.
 *
 * Every constant below is copied from the SDK rather than invented:
 *
 *   k_samplerate     osc_api.h            (48000)
 *   the param struct userosc.h            (field for field)
 *   the param enum   userosc.h
 *   the hook macros  userosc.h
 *
 * The hook macros matter as much as the values: OSC_CYCLE is not a function
 * name, it is `__attribute__((used)) _hook_cycle`, and it is the *macros* that
 * decide what the unit's entry points are called.  Standing them in as plain
 * names would compile the unit into seven symbols the device never looks for,
 * and the test would then be calling something the firmware does not.  So they
 * are copied too, and the test drives _hook_init / _hook_param / _hook_on /
 * _hook_off / _hook_mute / _hook_value / _hook_cycle -- the names the v1
 * loader resolves out of the 64-byte hook table.
 *
 * OSC_VALUE is the one macro the rfx units' stub (rfx/test/rghakkuh_prologue/
 * stub/userosc.h) does not carry, because none of them defines an OSC_VALUE.
 * wrap/v1/unit.c does define one -- empty, since a value hook is the effect
 * side's -- so the macro and its declaration are here as well.
 */

#include <stdint.h>

typedef int32_t q31_t;

#define k_samplerate (48000)

/* Value of the LFO implicitly applied to the shape parameter, the current
 * pitch, and the filter and resonance the patch is running with.  Copied field
 * for field; the wrapper reads only `pitch`. */
typedef struct user_osc_param {
    int32_t  shape_lfo;
    uint16_t pitch;
    uint16_t cutoff;
    uint16_t resonance;
    uint16_t reserved0[3];
} user_osc_param_t;

typedef enum {
    k_user_osc_param_id1 = 0,
    k_user_osc_param_id2,
    k_user_osc_param_id3,
    k_user_osc_param_id4,
    k_user_osc_param_id5,
    k_user_osc_param_id6,
    k_user_osc_param_shape,
    k_user_osc_param_shiftshape,
    k_num_user_osc_param_id
} user_osc_param_id_t;

#define OSC_INIT    __attribute__((used)) _hook_init
#define OSC_CYCLE   __attribute__((used)) _hook_cycle
#define OSC_NOTEON  __attribute__((used)) _hook_on
#define OSC_NOTEOFF __attribute__((used)) _hook_off
#define OSC_MUTE    __attribute__((used)) _hook_mute
#define OSC_VALUE   __attribute__((used)) _hook_value
#define OSC_PARAM   __attribute__((used)) _hook_param

#ifdef __cplusplus
extern "C" {
#endif

void _hook_init(uint32_t platform, uint32_t api);
void _hook_cycle(const user_osc_param_t * const params, int32_t *yn,
                 const uint32_t frames);
void _hook_on(const user_osc_param_t * const params);
void _hook_off(const user_osc_param_t * const params);
void _hook_mute(const user_osc_param_t * const params);
void _hook_value(uint16_t value);
void _hook_param(uint16_t index, uint16_t value);

#ifdef __cplusplus
}
#endif
