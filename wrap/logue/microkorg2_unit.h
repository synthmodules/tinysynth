/*
 * microkorg2_unit.h - minimal microKORG2 unit ABI, mirrored by hand.
 *
 * MicroKORG2 oscillator units use the same exported names as drumlogue units
 * but different header and descriptor layouts.  A unit receives eight voice
 * lanes and a runtime context; it owns no allocator and no envelope.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 *
 * Layout notes:
 *   unit_param_t  = 19 bytes
 *   unit_header_t = 286 bytes (39 + 13*19)
 *   desc          = 30 bytes on arm32
 *   osc context   = 52 bytes on arm32 (natural alignment, NOT packed)
 */
#ifndef TS_MICROKORG2_UNIT_H
#define TS_MICROKORG2_UNIT_H

#include <stddef.h>
#include <stdint.h>

#define MK2_MAX_PARAMS     13u
#define MK2_PARAM_NAME_LEN 8u
#define MK2_NAME_LEN       8u
#define MK2_MAX_VOICES     8u
#define MK2_MAX_CHUNK      256u

#define MK2_API_VERSION 0x00020100u
#define MK2_API_COMPAT(api) \
    ((((api) >> 16) & 0x7Fu) == ((MK2_API_VERSION >> 16) & 0x7Fu))

/* (7 << 8) | k_unit_module_osc */
#define MK2_TARGET_OSC 0x0704u

enum {
    MK2_ERR_NONE = 0,
    MK2_ERR_TARGET = -1,
    MK2_ERR_API = -2,
    MK2_ERR_SAMPLERATE = -4,
    MK2_ERR_GEOMETRY = -8,
    MK2_ERR_MEMORY = -16,
    MK2_ERR_UNDEF = -32
};

enum {
    MK2_PTYPE_NONE = 0, MK2_PTYPE_PERCENT, MK2_PTYPE_DB, MK2_PTYPE_CENTS,
    MK2_PTYPE_SEMI, MK2_PTYPE_OCT, MK2_PTYPE_HERTZ, MK2_PTYPE_KHERTZ,
    MK2_PTYPE_BPM, MK2_PTYPE_MSEC, MK2_PTYPE_SEC, MK2_PTYPE_ENUM,
    MK2_PTYPE_STRINGS, MK2_PTYPE_BITMAPS, MK2_PTYPE_DRYWET, MK2_PTYPE_PAN,
    MK2_PTYPE_SPREAD, MK2_PTYPE_ONOFF, MK2_PTYPE_MIDI_NOTE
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
    char    name[MK2_PARAM_NAME_LEN + 1];
} unit_param_t;

typedef struct unit_header {
    uint32_t    header_size;
    uint16_t    target;
    uint32_t    api;
    uint32_t    dev_id;
    uint32_t    unit_id;
    uint32_t    version;
    char        name[MK2_NAME_LEN + 1];
    uint32_t    num_presets;
    uint32_t    num_params;
    unit_param_t params[MK2_MAX_PARAMS];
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
    uint16_t target;
    uint32_t api;
    uint32_t samplerate;
    uint16_t frames_per_buffer;
    uint8_t  input_channels;
    uint8_t  output_channels;
    unit_runtime_hooks_t hooks;
} unit_runtime_desc_t;

#pragma pack(pop)

/* Natural alignment: pointers sit at 36 and 40, and the total is 52. */
typedef struct unit_runtime_osc_context {
    float    pitch[MK2_MAX_VOICES];
    uint8_t  trigger;               /* bit v = voice v */
    float   *unitModDataPlus;
    float   *unitModDataPlusMinus;
    uint8_t  modDataSize;
    uint16_t bufferOffset;
    uint8_t  voiceOffset;
    uint8_t  voiceLimit;
    uint16_t outputStride;
} unit_runtime_osc_context_t;

#if defined(__SIZEOF_POINTER__) && (__SIZEOF_POINTER__ == 4)
typedef char mk2_param_size_check[(sizeof(unit_param_t) == 19) ? 1 : -1];
typedef char mk2_header_size_check[(sizeof(unit_header_t) == 286) ? 1 : -1];
typedef char mk2_desc_size_check[(sizeof(unit_runtime_desc_t) == 30) ? 1 : -1];
typedef char mk2_ctx_size_check[(sizeof(unit_runtime_osc_context_t) == 52) ? 1 : -1];
typedef char mk2_name_offset_check[(offsetof(unit_header_t, name) == 22) ? 1 : -1];
typedef char mk2_params_offset_check[(offsetof(unit_header_t, params) == 39) ? 1 : -1];
#endif

#define TS_UNIT_EXPORT __attribute__((used, visibility("default")))
#define TS_UNIT_HEADER __attribute__((used, visibility("default"), section(".unit_header")))

#endif /* TS_MICROKORG2_UNIT_H */
