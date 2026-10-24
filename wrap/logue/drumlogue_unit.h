/*
 * drumlogue_unit.h - minimal drumlogue unit ABI, mirrored by hand.
 *
 * The drumlogue unit is a 32-bit armhf shared object exporting unit_header and
 * the unit_* callbacks.  This file reproduces only what a synth wrapper needs;
 * it is not a copy of the SDK.  MIT License.  Copyright (c) 2026 Gerard Braad.
 *
 * Layout notes (all under #pragma pack(1)):
 *   unit_param_t  = 23 bytes (not the 24 the SDK comment claims)
 *   unit_header_t = 596 bytes (44 + 24*23)
 *   desc          = 26 bytes on arm32
 */
#ifndef TS_DRUM_LOGUE_UNIT_H
#define TS_DRUM_LOGUE_UNIT_H

#include <stddef.h>
#include <stdint.h>

#define DL_MAX_PARAMS     24u
#define DL_PARAM_NAME_LEN 12u
#define DL_NAME_LEN       13u

#define DL_API_VERSION 0x00020000u
#define DL_API_COMPAT(api) \
    ((((api) >> 16) & 0x7Fu) == ((DL_API_VERSION >> 16) & 0x7Fu))

/* (4 << 8) | k_unit_module_synth */
#define DL_TARGET_SYNTH 0x0405u

enum {
    DL_MODULE_GLOBAL = 0, DL_MODULE_MODFX, DL_MODULE_DELFX, DL_MODULE_REVFX,
    DL_MODULE_OSC, DL_MODULE_SYNTH, DL_MODULE_MASTERFX, DL_MODULE_GENERICFX
};

enum {
    DL_ERR_NONE = 0,
    DL_ERR_TARGET = -1,
    DL_ERR_API = -2,
    DL_ERR_SAMPLERATE = -4,
    DL_ERR_GEOMETRY = -8,
    DL_ERR_MEMORY = -16,
    DL_ERR_UNDEF = -32
};

enum {
    DL_PTYPE_NONE = 0, DL_PTYPE_PERCENT, DL_PTYPE_DB, DL_PTYPE_CENTS,
    DL_PTYPE_SEMI, DL_PTYPE_OCT, DL_PTYPE_HERTZ, DL_PTYPE_KHERTZ,
    DL_PTYPE_BPM, DL_PTYPE_MSEC, DL_PTYPE_SEC, DL_PTYPE_ENUM,
    DL_PTYPE_STRINGS, DL_PTYPE_BITMAPS, DL_PTYPE_DRYWET, DL_PTYPE_PAN,
    DL_PTYPE_SPREAD, DL_PTYPE_ONOFF, DL_PTYPE_MIDI_NOTE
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
    char    name[DL_PARAM_NAME_LEN + 1];
} unit_param_t;

typedef struct unit_header {
    uint32_t    header_size;
    uint16_t    target;
    uint32_t    api;
    uint32_t    dev_id;
    uint32_t    unit_id;
    uint32_t    version;
    char        name[DL_NAME_LEN + 1];
    uint32_t    num_presets;
    uint32_t    num_params;
    unit_param_t params[DL_MAX_PARAMS];
} unit_header_t;

typedef uint8_t (*unit_runtime_get_num_sample_banks_ptr)(void);
typedef uint8_t (*unit_runtime_get_num_samples_for_bank_ptr)(uint8_t);
typedef const void *(*unit_runtime_get_sample_ptr)(uint8_t, uint8_t);

typedef struct unit_runtime_desc {
    uint16_t target;
    uint32_t api;
    uint32_t samplerate;
    uint16_t frames_per_buffer;
    uint8_t  input_channels;
    uint8_t  output_channels;
    unit_runtime_get_num_sample_banks_ptr      get_num_sample_banks;
    unit_runtime_get_num_samples_for_bank_ptr  get_num_samples_for_bank;
    unit_runtime_get_sample_ptr                get_sample;
} unit_runtime_desc_t;

#pragma pack(pop)

/* The wrapper is compiled for arm32 only; these guards catch a host build. */
#if defined(__SIZEOF_POINTER__) && (__SIZEOF_POINTER__ == 4)
typedef char dl_param_size_check[(sizeof(unit_param_t) == 23) ? 1 : -1];
typedef char dl_header_size_check[(sizeof(unit_header_t) == 596) ? 1 : -1];
typedef char dl_desc_size_check[(sizeof(unit_runtime_desc_t) == 26) ? 1 : -1];
typedef char dl_name_offset_check[(offsetof(unit_header_t, name) == 22) ? 1 : -1];
typedef char dl_params_offset_check[(offsetof(unit_header_t, params) == 44) ? 1 : -1];
#endif

#define TS_UNIT_EXPORT __attribute__((used, visibility("default")))
#define TS_UNIT_HEADER __attribute__((used, visibility("default"), section(".unit_header")))

#endif /* TS_DRUM_LOGUE_UNIT_H */
