/*
 * nts1mk2_unit.h - minimal NTS-1 mkII unit ABI, mirrored by hand.
 *
 * An NTS-1 mkII unit is a Cortex-M7 shared object loaded by the instrument.
 * It exports unit_init() and the other entry points by name, and carries a
 * unit_header_t in .unit_header that names it and describes its ten
 * parameters.  This header is the SDK's runtime.h/unit_osc.h reduced to the
 * parts a unit needs, so the wrapper compiles and its checks run on a host
 * without an ARM target or CMSIS.
 *
 * Differences from the other logue v2 platforms wrapped in this tree:
 *
 *   - target is (5 << 8), not drumlogue's (4 << 8) or microKORG2's (7 << 8),
 *     and the module nibble is 4 (oscillator);
 *   - the header has two reserved words between the name and num_params;
 *   - the runtime descriptor's target is 32-bit, not 16-bit;
 *   - one oscillator voice, not microKORG2's eight lanes, and the runtime
 *     context is pitch/shape only.  The instrument's sequencer gates arrive
 *     as note 0xFF.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 *
 * Layout notes (verified with the SDK 2.0.0 headers and an ARM compiler):
 *   unit_param_t  = 32 bytes
 *   unit_header_t = 408 bytes (56 + 11*32)
 *   desc          = 32 bytes on arm32 (packed!)
 *   osc context   = 16 bytes on arm32 (natural alignment, NOT packed)
 */
#ifndef TS_NTS1MK2_UNIT_H
#define TS_NTS1MK2_UNIT_H

#include <stddef.h>
#include <stdint.h>

/* A unit may expose ten; the header still has an eleventh descriptor slot. */
#define NTS1MK2_MAX_PARAMS       10u
#define NTS1MK2_HEADER_PARAMS    11u
#define NTS1MK2_PARAM_NAME_LEN   21u
#define NTS1MK2_NAME_LEN         19u

#define NTS1MK2_API_VERSION 0x00020000u    /* 2.0.0 */
#define NTS1MK2_API_COMPAT(api) \
    ((((api) >> 16) & 0x7Fu) == ((NTS1MK2_API_VERSION >> 16) & 0x7Fu))

/* (5 << 8) | k_unit_module_osc */
#define NTS1MK2_TARGET_OSC 0x0504u

enum {
    NTS1MK2_ERR_NONE = 0,
    NTS1MK2_ERR_TARGET = -1,
    NTS1MK2_ERR_API = -2,
    NTS1MK2_ERR_SAMPLERATE = -4,
    NTS1MK2_ERR_GEOMETRY = -8,
    NTS1MK2_ERR_MEMORY = -16,
    NTS1MK2_ERR_UNDEF = -32
};

/* The SDK's k_unit_param_type_*; an empty string type is 0. */
enum {
    NTS1MK2_PTYPE_NONE = 0, NTS1MK2_PTYPE_PERCENT, NTS1MK2_PTYPE_DB,
    NTS1MK2_PTYPE_CENTS, NTS1MK2_PTYPE_SEMI, NTS1MK2_PTYPE_OCT,
    NTS1MK2_PTYPE_HERTZ, NTS1MK2_PTYPE_KHERTZ, NTS1MK2_PTYPE_BPM,
    NTS1MK2_PTYPE_MSEC, NTS1MK2_PTYPE_SEC, NTS1MK2_PTYPE_ENUM,
    NTS1MK2_PTYPE_STRINGS, NTS1MK2_PTYPE_RESERVED0, NTS1MK2_PTYPE_DRYWET,
    NTS1MK2_PTYPE_PAN, NTS1MK2_PTYPE_SPREAD, NTS1MK2_PTYPE_ONOFF,
    NTS1MK2_PTYPE_MIDI_NOTE
};

#pragma pack(push, 1)

typedef struct unit_param {
    int16_t min;
    int16_t max;
    int16_t center;
    int16_t init;
    uint8_t type;
    uint8_t frac : 4;
    uint8_t frac_mode : 1;
    uint8_t reserved : 3;
    char    name[NTS1MK2_PARAM_NAME_LEN + 1];
} unit_param_t;

typedef struct unit_header {
    uint32_t    header_size;
    uint32_t    target;
    uint32_t    api;
    uint32_t    dev_id;
    uint32_t    unit_id;
    uint32_t    version;
    char        name[NTS1MK2_NAME_LEN + 1];
    uint32_t    reserved0;
    uint32_t    reserved1;
    uint32_t    num_params;
    unit_param_t params[NTS1MK2_HEADER_PARAMS];
} unit_header_t;

typedef uint8_t *(*unit_runtime_sdram_alloc_ptr)(size_t size);
typedef void (*unit_runtime_sdram_free_ptr)(const uint8_t *mem);
typedef size_t (*unit_runtime_sdram_avail_ptr)(void);

typedef struct unit_runtime_hooks {
    const void *runtime_context;
    unit_runtime_sdram_alloc_ptr sdram_alloc;
    unit_runtime_sdram_free_ptr  sdram_free;
    unit_runtime_sdram_avail_ptr sdram_avail;
} unit_runtime_hooks_t;

typedef struct unit_runtime_desc {
    uint32_t target;
    uint32_t api;
    uint32_t samplerate;
    uint16_t frames_per_buffer;
    uint8_t  input_channels;
    uint8_t  output_channels;
    unit_runtime_hooks_t hooks;
} unit_runtime_desc_t;

#pragma pack(pop)

/* Natural alignment, as in the SDK: the pointer sits at 12 on arm32. */
typedef struct unit_runtime_osc_context {
    int32_t  shape_lfo;          /* Q31 */
    uint16_t pitch;              /* high byte note, low byte fraction */
    uint16_t cutoff;
    uint16_t resonance;
    uint8_t  amp_eg_phase;
    uint8_t  amp_eg_state : 3;
    uint8_t  padding0 : 5;
    void   (*notify_input_usage)(uint8_t);
} unit_runtime_osc_context_t;

typedef char nts1mk2_param_size_check[(sizeof(unit_param_t) == 32) ? 1 : -1];
typedef char nts1mk2_header_size_check[(sizeof(unit_header_t) == 408) ? 1 : -1];
typedef char nts1mk2_name_offset_check[
    (offsetof(unit_header_t, name) == 24) ? 1 : -1];
typedef char nts1mk2_numparams_offset_check[
    (offsetof(unit_header_t, num_params) == 52) ? 1 : -1];
typedef char nts1mk2_params_offset_check[
    (offsetof(unit_header_t, params) == 56) ? 1 : -1];

#if defined(__SIZEOF_POINTER__) && (__SIZEOF_POINTER__ == 4)
typedef char nts1mk2_desc_size_check[(sizeof(unit_runtime_desc_t) == 32) ? 1 : -1];
typedef char nts1mk2_ctx_size_check[
    (sizeof(unit_runtime_osc_context_t) == 16) ? 1 : -1];
typedef char nts1mk2_target_offset_check[
    (offsetof(unit_runtime_desc_t, api) == 4) ? 1 : -1];
typedef char nts1mk2_hooks_offset_check[
    (offsetof(unit_runtime_desc_t, hooks) == 16) ? 1 : -1];
#endif

#define TS_NTS1MK2_EXPORT __attribute__((used, visibility("default")))
#define TS_NTS1MK2_HEADER \
    __attribute__((used, visibility("default"), section(".unit_header")))

#endif /* TS_NTS1MK2_UNIT_H */
