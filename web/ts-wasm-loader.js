/*
 * ts-wasm-loader.js - host a portable tinysynth module in the browser.
 *
 * A portable module is wasm32 content in a .synthmodule file (the same file
 * the drumlogue host loads, named <name>-wasm.synthmodule).  A native build of
 * the same module wears the same extension and starts with "\177ELF"; this
 * loader says so instead of letting WebAssembly.instantiate fail on it.
 *
 * This is the web face of the same ABI ts_wasm_module.c implements on the
 * device (wrap/wasm/ts_wasm.h): a module is wasm32 with no imports, one
 * instance is one voice pool, and the host reads a pointer-free descriptor out
 * of linear memory.  Everything here runs through the plain WebAssembly API --
 * no WAMR, no WASI, no allocator.
 *
 *   const mod = await TinyWasmModule.fromBuffer(await file.arrayBuffer());
 *   mod.init(audioContext.sampleRate);
 *   mod.noteOn(60, 127);
 *   mod.renderInto(left, right, 512, 1 / 32768);
 *
 * The class is a window global rather than an ES module, so the page works
 * when opened from the filesystem as well as from a server.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */

(function () {
    'use strict';

    var TS_WASM_MAGIC = 0x4D575354;   /* "TSWM" */
    var TS_WASM_ABI_MAJOR = 1;
    var TS_MAX_PARAMS = 8;
    var TS_MAX_FRAMES = 256;
    var INFO_BYTES = 48;              /* sizeof(ts_wasm_info_t) */
    var PARAM_BYTES = 24;             /* sizeof(ts_wasm_param_t) */

    var REQUIRED = [
        'ts_wasm_info_ptr', 'ts_wasm_init', 'ts_wasm_reset', 'ts_wasm_render',
        'ts_wasm_set_param', 'ts_wasm_get_param', 'ts_wasm_note_on',
        'ts_wasm_note_off', 'ts_wasm_all_notes_off', 'ts_wasm_set_env_bypass'
    ];

    function TinyWasmModule(instance, fileName) {
        this.instance = instance;
        this.exports = instance.exports;
        this.memory = this.exports.memory;
        this.fileName = fileName || '';
        this.name = fileName || 'Module';
        this.params = [];
        this.numParams = 0;
        this.maxFrames = TS_MAX_FRAMES;
        this.audioOff = 0;
        this.audioFrames = 0;
        this.ready = false;
        this.decoder = new TextDecoder();
        this.scratch = new Int16Array(TS_MAX_FRAMES);

        this._readInfo();
    }

    /** Wasm binaries start with "\0asm"; native ones start with "\177ELF". */
    TinyWasmModule.isWasm = function (buffer) {
        if (!buffer || buffer.byteLength < 4) return false;
        var b = new Uint8Array(buffer, 0, 4);
        return b[0] === 0x00 && b[1] === 0x61 && b[2] === 0x73 && b[3] === 0x6d;
    };

    /**
     * Instantiate a portable module and check that it is a tinysynth one.
     * A module with imports (WASI, libc) fails here with the browser's own
     * message; a module without the descriptor fails the checks below.
     */
    TinyWasmModule.fromBuffer = function (buffer, fileName) {
        if (!TinyWasmModule.isWasm(buffer)) {
            return Promise.reject(new Error(
                (fileName || 'that file') + ' is not portable: it is a native ' +
                'build (.synthmodule files with ELF contents run on the ' +
                'device, not in a browser)'));
        }
        return WebAssembly.instantiate(buffer)
            .then(function (result) {
                return new TinyWasmModule(result.instance, fileName);
            });
    };

    TinyWasmModule.prototype._readInfo = function () {
        var exp = this.exports;

        if (!this.memory) throw new Error('module has no memory export');
        for (var i = 0; i < REQUIRED.length; i++) {
            if (typeof exp[REQUIRED[i]] !== 'function')
                throw new Error('not a tinysynth module: missing ' +
                                REQUIRED[i]);
        }

        var ptr = exp.ts_wasm_info_ptr() >>> 0;
        var bytes = this.memory.buffer.byteLength;
        var dv = new DataView(this.memory.buffer);

        if (ptr + INFO_BYTES > bytes)
            throw new Error('tinysynth descriptor is outside linear memory');

        var magic = dv.getUint32(ptr + 0, true);
        var abi = dv.getUint32(ptr + 4, true);
        var structSize = dv.getUint32(ptr + 8, true);

        if (magic !== TS_WASM_MAGIC)
            throw new Error('not a tinysynth module (bad magic)');
        if ((abi >>> 16) !== TS_WASM_ABI_MAJOR)
            throw new Error('unsupported tinysynth ABI version 0x' +
                            abi.toString(16));
        if (structSize < INFO_BYTES)
            throw new Error('tinysynth descriptor is shorter than the ABI');

        var nameOff = dv.getUint32(ptr + 12, true);
        var numParams = dv.getUint32(ptr + 16, true);
        var maxFrames = dv.getUint32(ptr + 24, true);
        var paramsOff = dv.getUint32(ptr + 32, true);
        var audioOff = dv.getUint32(ptr + 36, true);
        var audioFrames = dv.getUint32(ptr + 40, true);

        if (numParams > TS_MAX_PARAMS)
            throw new Error('module declares ' + numParams +
                            ' parameters; the ABI allows ' + TS_MAX_PARAMS);

        if (maxFrames === 0 || maxFrames > TS_MAX_FRAMES) maxFrames = TS_MAX_FRAMES;
        if (audioFrames === 0 || audioFrames > TS_MAX_FRAMES)
            audioFrames = TS_MAX_FRAMES;
        if (audioOff + audioFrames * 2 > bytes)
            throw new Error('module audio buffer is outside linear memory');
        if (numParams && paramsOff + numParams * PARAM_BYTES > bytes)
            throw new Error('module parameter table is outside linear memory');

        this.name = this._stringAt(nameOff, 32) || this.fileName || 'Module';
        this.numParams = numParams;
        this.maxFrames = maxFrames;
        this.audioOff = audioOff;
        this.audioFrames = audioFrames;

        for (var p = 0; p < numParams; p++) {
            var base = paramsOff + p * PARAM_BYTES;
            var min = dv.getInt32(base + 0, true);
            var max = dv.getInt32(base + 4, true);
            var init = dv.getInt32(base + 12, true);

            this.params.push({
                id: p,
                name: this._stringAt(dv.getUint32(base + 20, true), 32) ||
                      ('P' + (p + 1)),
                min: min,
                max: max,
                center: dv.getInt32(base + 8, true),
                init: init,
                type: dv.getUint32(base + 16, true),
                value: init
            });
        }
    };

    TinyWasmModule.prototype._stringAt = function (off, maxLen) {
        if (!off) return '';
        var mem = new Uint8Array(this.memory.buffer);
        if (off >= mem.length) return '';

        var end = off;
        var limit = Math.min(mem.length, off + (maxLen || 64));
        while (end < limit && mem[end] !== 0) end++;
        return this.decoder.decode(mem.subarray(off, end));
    };

    /** Reset the module to its declared defaults.  0 on success. */
    TinyWasmModule.prototype.init = function (samplerate) {
        var rc = this.exports.ts_wasm_init(samplerate >>> 0, this.maxFrames);
        if (rc !== 0) throw new Error('ts_wasm_init failed (' + rc + ')');

        /* The host does not own the envelope here: the module's own ADSR
         * shapes the note, exactly as on the drumlogue. */
        this.exports.ts_wasm_set_env_bypass(0);
        if (typeof this.exports.ts_wasm_set_tempo === 'function')
            this.exports.ts_wasm_set_tempo(120);

        for (var i = 0; i < this.params.length; i++)
            this.params[i].value = this.getParam(i);
        this.ready = true;
        return this;
    };

    TinyWasmModule.prototype.reset = function () {
        if (this.ready) this.exports.ts_wasm_reset();
    };

    /**
     * Render `frames` mono Q15 samples and write them to both float channels.
     * The module's own render may be shorter than the audio callback, so this
     * loops in blocks of at most its declared max_frames.
     */
    TinyWasmModule.prototype.renderInto = function (left, right, frames, gain) {
        if (!this.ready) return;

        var max = this.maxFrames;
        var done = 0;

        while (done < frames) {
            var n = Math.min(max, frames - done);
            this.exports.ts_wasm_render(n);

            var samples = this._samples(n);
            var g = gain === undefined ? 1.0 / 32768.0 : gain;

            for (var i = 0; i < n; i++) {
                var v = samples[i] * g;
                left[done + i] = v;
                right[done + i] = v;
            }
            done += n;
        }
    };

    TinyWasmModule.prototype._samples = function (n) {
        var byteOff = this.audioOff;

        if ((byteOff % 2) === 0) {
            var buf = this.memory.buffer;
            if (byteOff + n * 2 <= buf.byteLength)
                return new Int16Array(buf, byteOff, n);
        }

        /* An odd offset cannot be viewed as int16; copy it bytewise. */
        var dv = new DataView(this.memory.buffer);
        for (var i = 0; i < n; i++)
            this.scratch[i] = dv.getInt16(byteOff + i * 2, true);
        return this.scratch.subarray(0, n);
    };

    TinyWasmModule.prototype.setParam = function (id, value) {
        if (id < 0 || id >= this.params.length) return;
        this.params[id].value = value;
        this.exports.ts_wasm_set_param(id >>> 0, value | 0);
    };

    TinyWasmModule.prototype.getParam = function (id) {
        if (id < 0 || id >= this.params.length) return 0;
        return this.exports.ts_wasm_get_param(id >>> 0) | 0;
    };

    /** The module's own name for its current value, or ''. */
    TinyWasmModule.prototype.paramWord = function (id, width) {
        if (typeof this.exports.ts_wasm_param_str !== 'function') return '';
        if (id < 0 || id >= this.params.length) return '';
        var value = this.params[id].value;
        var off = this.exports.ts_wasm_param_str(id >>> 0, value | 0,
                                                 (width || 8) >>> 0) >>> 0;
        return this._stringAt(off, 32);
    };

    TinyWasmModule.prototype.noteOn = function (note, velocity) {
        if (this.ready) this.exports.ts_wasm_note_on(note & 0x7f,
                                                     velocity & 0x7f);
    };

    TinyWasmModule.prototype.noteOff = function (note) {
        if (this.ready) this.exports.ts_wasm_note_off(note & 0x7f);
    };

    TinyWasmModule.prototype.allNotesOff = function () {
        if (this.ready) this.exports.ts_wasm_all_notes_off();
    };

    TinyWasmModule.prototype.pitchBend = function (bend) {
        if (this.ready && typeof this.exports.ts_wasm_pitch_bend === 'function')
            this.exports.ts_wasm_pitch_bend(bend & 0x3fff);
    };

    TinyWasmModule.prototype.channelPressure = function (pressure) {
        if (this.ready &&
            typeof this.exports.ts_wasm_channel_pressure === 'function')
            this.exports.ts_wasm_channel_pressure(pressure & 0x7f);
    };

    TinyWasmModule.prototype.dispose = function () {
        if (!this.ready) return;
        this.allNotesOff();
        this.ready = false;
    };

    window.TinyWasmModule = TinyWasmModule;
})();
