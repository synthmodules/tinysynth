/*
 * app.js - the TinySynth web host.
 *
 * A module row (the UNIT knob: one module is selected at a time), one panel
 * with that module's own parameters, and a keyboard.  Rendering happens in an
 * audio callback: the selected module's ts_wasm_render() fills a Q15 buffer,
 * which is scaled to float and copied to both channels.  The interface and
 * styling follow regine-wasm's Rehost.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */

(function () {
    'use strict';

    var AUDIO_BUFFER = 512;
    var CC_FIRST = 20;          /* MIDI CC 20..27 reach parameters 1..8 */

    function TinySynthApp() {
        this.audioContext = null;
        this.masterGain = null;
        this.processor = null;
        this.midiAccess = null;
        this.modules = [];
        this.selected = -1;
        this.keyboard = null;
        this.lastFileName = '';

        this.bind();
        this.setupKeyboard();
        this.requestMIDIAccess();
        this.autoLoad();
    }

    /* ?src=a.synthmodule[,b.synthmodule] loads modules without a click, so
     * a page can be linked straight to a build. */
    TinySynthApp.prototype.autoLoad = function () {
        var self = this;
        var src = new URLSearchParams(window.location.search).get('src');

        if (!src) return;
        src.split(',').forEach(function (url) {
            url = url.trim();
            if (url) self.loadUrl(url, url.split('/').pop());
        });
    };

    /* ----------------------------------------------------------- wiring -- */

    TinySynthApp.prototype.bind = function () {
        var self = this;

        document.getElementById('loadBtn').addEventListener('click', function () {
            document.getElementById('fileInput').click();
        });

        document.getElementById('fileInput').addEventListener('change', function (e) {
            self.loadFiles(e.target.files);
            e.target.value = '';
        });

        Array.prototype.forEach.call(
            document.querySelectorAll('button[data-src]'),
            function (button) {
                button.addEventListener('click', function () {
                    self.loadUrl(button.getAttribute('data-src'),
                                  button.textContent);
                });
            });

        document.getElementById('panelClose').addEventListener('click', function () {
            self.closePanel();
        });

        document.getElementById('unloadBtn').addEventListener('click', function () {
            self.unloadSelected();
        });

        document.getElementById('panicBtn').addEventListener('click', function () {
            var m = self.current();
            if (m) m.mod.allNotesOff();
        });

        var volume = document.getElementById('masterVolume');
        volume.addEventListener('input', function () {
            var value = parseInt(volume.value, 10);
            document.getElementById('volumeValue').textContent = value + '%';
            if (self.masterGain)
                self.masterGain.gain.value = value / 100;
        });

        /* A dropped .synthmodule lands in the module list.  The whole page is the
         * target so the file does not have to be aimed at the section. */
        ['dragenter', 'dragover'].forEach(function (type) {
            document.addEventListener(type, function (e) {
                e.preventDefault();
                document.body.classList.add('drag-over');
            });
        });
        ['dragleave', 'drop'].forEach(function (type) {
            document.addEventListener(type, function (e) {
                e.preventDefault();
                if (type === 'drop' || e.relatedTarget === null)
                    document.body.classList.remove('drag-over');
            });
        });
        document.addEventListener('drop', function (e) {
            if (e.dataTransfer && e.dataTransfer.files)
                self.loadFiles(e.dataTransfer.files);
        });
    };

    TinySynthApp.prototype.setupKeyboard = function () {
        var self = this;
        var container = document.getElementById('pianoKeyboard');
        if (!window.PianoKeyboard || !container) return;

        this.keyboard = new PianoKeyboard(container, {
            octaves: 2,
            baseOctave: 3,
            showLabels: true,
            enableTouch: true,
            enableMouse: true
        });

        this.keyboard.addEventListener('noteon', function (e) {
            var m = self.current();
            self.ensureAudio();
            if (m) m.mod.noteOn(e.detail.note, e.detail.velocity);
        });

        this.keyboard.addEventListener('noteoff', function (e) {
            var m = self.current();
            if (m) m.mod.noteOff(e.detail.note);
        });

        var octave = 3;

        document.getElementById('octaveDown').addEventListener('click', function () {
            if (octave > 2) {
                octave--;
                document.getElementById('octaveDisplay').textContent = 'C' + octave;
                self.allNotesOff();
                self.keyboard.setBaseOctave(octave);
            }
        });

        document.getElementById('octaveUp').addEventListener('click', function () {
            if (octave < 5) {
                octave++;
                document.getElementById('octaveDisplay').textContent = 'C' + octave;
                self.allNotesOff();
                self.keyboard.setBaseOctave(octave);
            }
        });
    };

    /* ------------------------------------------------------------ audio -- */

    TinySynthApp.prototype.ensureAudio = function () {
        var self = this;

        if (this.audioContext) {
            if (this.audioContext.state === 'suspended')
                this.audioContext.resume();
            return Promise.resolve(this.audioContext);
        }

        var Context = window.AudioContext || window.webkitAudioContext;
        if (!Context) {
            this.setStatus('This browser has no Web Audio API', true);
            return Promise.resolve(null);
        }

        try {
            this.audioContext = new Context({ sampleRate: 48000 });
        } catch (err) {
            this.audioContext = new Context();
        }

        this.masterGain = this.audioContext.createGain();
        this.masterGain.gain.value =
            parseInt(document.getElementById('masterVolume').value, 10) / 100;
        this.masterGain.connect(this.audioContext.destination);

        this.processor = this.audioContext.createScriptProcessor(
            AUDIO_BUFFER, 2, 2);

        this.processor.onaudioprocess = function (e) {
            var left = e.outputBuffer.getChannelData(0);
            var right = e.outputBuffer.getChannelData(1);
            var frames = e.outputBuffer.length;
            var entry = self.current();

            left.fill(0);
            right.fill(0);

            if (entry && entry.mod.ready)
                entry.mod.renderInto(left, right, frames);
        };

        this.processor.connect(this.masterGain);

        var status = document.getElementById('audioStatus');
        status.textContent = 'Audio: Active';
        status.style.borderColor = '#CF1A37';

        if (this.audioContext.state === 'suspended')
            this.audioContext.resume();

        return Promise.resolve(this.audioContext);
    };

    /* ------------------------------------------------------ module list -- */

    TinySynthApp.prototype.current = function () {
        return this.selected >= 0 ? this.modules[this.selected] : null;
    };

    TinySynthApp.prototype.setStatus = function (text, error) {
        var el = document.getElementById('loadStatus');
        el.textContent = text;
        el.classList.toggle('error', !!error);
    };

    TinySynthApp.prototype.loadFiles = function (files) {
        var self = this;

        Array.prototype.forEach.call(files, function (file) {
            if (!/\.(synthmodule|wasm)$/i.test(file.name)) return;
            file.arrayBuffer().then(function (buffer) {
                return self.addModule(buffer, file.name);
            }).catch(function (err) {
                self.setStatus(file.name + ': ' + err.message, true);
            });
        });
    };

    TinySynthApp.prototype.loadUrl = function (url, label) {
        var self = this;

        this.setStatus('Loading ' + label + '...');
        fetch(url).then(function (response) {
            if (!response.ok) throw new Error('HTTP ' + response.status);
            return response.arrayBuffer();
        }).then(function (buffer) {
            return self.addModule(buffer, url.split('/').pop());
        }).catch(function (err) {
            self.setStatus('Could not load ' + url + ' (' + err.message +
                           ').  Build the module with make wasm MODULE=<name> ' +
                           'and serve the repository root (python3 -m ' +
                           'http.server) so web/ can reach build/.', true);
        });
    };

    TinySynthApp.prototype.addModule = function (buffer, fileName) {
        var self = this;

        return TinyWasmModule.fromBuffer(buffer, fileName).then(function (mod) {
            return self.ensureAudio().then(function (ctx) {
                if (!ctx) throw new Error('no audio context');
                mod.init(ctx.sampleRate);

                var entry = {
                    mod: mod,
                    fileName: fileName,
                    button: null,
                    label: self.uniqueLabel(mod.name)
                };
                self.modules.push(entry);
                self.addButton(entry);

                self.setStatus('Loaded ' + entry.label + ' from ' + fileName +
                               ' (' + (buffer.byteLength / 1024).toFixed(1) +
                               ' KB, ' + mod.numParams + ' parameters)');
                self.select(self.modules.length - 1);
                return entry;
            });
        });
    };

    TinySynthApp.prototype.uniqueLabel = function (name) {
        var used = this.modules.map(function (m) { return m.label; });
        if (used.indexOf(name) < 0) return name;

        var n = 2;
        while (used.indexOf(name + ' ' + n) >= 0) n++;
        return name + ' ' + n;
    };

    TinySynthApp.prototype.addButton = function (entry) {
        var self = this;
        var button = document.createElement('button');

        button.className = 'unit-btn';
        button.textContent = entry.label;
        button.addEventListener('click', function () {
            /* Look the entry up now: unloading an earlier module shifts the
             * indices under us. */
            self.select(self.modules.indexOf(entry));
        });

        document.getElementById('unitButtons').insertBefore(
            button, document.getElementById('loadBtn'));
        entry.button = button;
    };

    TinySynthApp.prototype.select = function (index) {
        if (index < 0 || index >= this.modules.length) return;

        var previous = this.current();
        if (index === this.selected) {
            /* The UNIT button of the module already playing: show or hide its
             * panel, the way a second press of a panel button does. */
            this.togglePanel();
            return;
        }

        if (previous) previous.mod.allNotesOff();

        this.selected = index;

        this.modules.forEach(function (entry, i) {
            entry.button.classList.toggle('active', i === index);
        });

        this.openPanel();
    };

    TinySynthApp.prototype.togglePanel = function () {
        var panel = document.getElementById('unitPanel');
        if (panel.style.display === 'none') this.openPanel();
        else this.closePanel();
    };

    TinySynthApp.prototype.openPanel = function () {
        var entry = this.current();
        var panel = document.getElementById('unitPanel');

        if (!entry) {
            panel.style.display = 'none';
            return;
        }

        panel.style.display = 'block';
        this.buildPanel(entry);
    };

    TinySynthApp.prototype.closePanel = function () {
        document.getElementById('unitPanel').style.display = 'none';
    };

    TinySynthApp.prototype.unloadSelected = function () {
        var index = this.selected;
        if (index < 0) return;

        var entry = this.modules[index];
        entry.mod.dispose();
        entry.button.remove();
        this.modules.splice(index, 1);

        if (this.modules.length === 0) {
            this.selected = -1;
            document.getElementById('unitPanel').style.display = 'none';
            this.setStatus('No module loaded');
            return;
        }

        var next = Math.min(index, this.modules.length - 1);
        this.selected = -1;
        this.select(next);
        this.setStatus('Unloaded ' + entry.label);
    };

    /* ------------------------------------------------------- parameters -- */

    TinySynthApp.prototype.buildPanel = function (entry) {
        var self = this;
        var mod = entry.mod;

        document.getElementById('panelTitle').textContent = entry.label;
        document.getElementById('panelMeta').textContent =
            entry.fileName + '  ·  ' + mod.numParams + ' parameters  ·  ' +
            mod.maxFrames + ' frames  ·  ' + mod.audioFrames + '-sample buffer';

        var section = document.getElementById('paramsSection');
        section.innerHTML = '';

        if (mod.params.length === 0) {
            section.innerHTML = '<div class="placeholder">This module has no parameters</div>';
            return;
        }

        var grid = document.createElement('div');
        grid.className = 'knob-grid';

        mod.params.forEach(function (param) {
            var cell = document.createElement('div');
            cell.className = 'knob-cell';

            var knob = document.createElement('pad-knob');
            knob.setAttribute('size', '64');
            knob.setAttribute('min', String(param.min));
            knob.setAttribute('max', String(param.max));
            knob.setAttribute('value', String(param.value));
            knob.setAttribute('default', String(param.init));
            knob.setAttribute('label', param.name);
            knob.setAttribute('sublabel', param.min + '..' + param.max);

            var word = document.createElement('div');
            word.className = 'knob-word';
            word.textContent = mod.paramWord(param.id, 8);

            knob.addEventListener('cc-change', function (e) {
                var value = parseInt(e.detail.value, 10);
                mod.setParam(param.id, value);
                word.textContent = mod.paramWord(param.id, 8);
            });

            cell.appendChild(knob);
            cell.appendChild(word);
            grid.appendChild(cell);
        });

        section.appendChild(grid);

        var hint = document.createElement('div');
        hint.className = 'load-status';
        hint.textContent = 'MIDI CC 20-27 reach the first eight parameters.  ' +
                           'Double-click a knob to return it to its default.';
        section.appendChild(hint);
    };

    TinySynthApp.prototype.allNotesOff = function () {
        var m = this.current();
        if (m) m.mod.allNotesOff();
    };

    /* ------------------------------------------------------------- MIDI -- */

    TinySynthApp.prototype.requestMIDIAccess = function () {
        var self = this;
        var status = document.getElementById('midiStatus');

        if (!navigator.requestMIDIAccess) {
            status.textContent = 'MIDI: Not supported';
            return;
        }

        navigator.requestMIDIAccess().then(function (access) {
            self.midiAccess = access;

            var inputs = Array.from(access.inputs.values());
            if (inputs.length === 0) {
                status.textContent = 'MIDI: No devices';
            } else {
                status.textContent = 'MIDI: ' + inputs.length + ' device(s)';
                status.style.borderColor = '#CF1A37';
                inputs.forEach(function (input) {
                    input.onmidimessage = function (event) {
                        self.handleMIDI(event);
                    };
                });
            }

            access.onstatechange = function () {
                var now = Array.from(access.inputs.values());
                status.textContent = 'MIDI: ' + now.length + ' device(s)';
                status.style.borderColor = now.length ? '#CF1A37' : '#333';
                now.forEach(function (input) {
                    input.onmidimessage = function (event) {
                        self.handleMIDI(event);
                    };
                });
            };
        }).catch(function () {
            status.textContent = 'MIDI: Access denied';
        });
    };

    TinySynthApp.prototype.handleMIDI = function (event) {
        var data = event.data;
        var status = data[0] & 0xf0;
        var d1 = data[1];
        var d2 = data[2];
        var entry = this.current();

        if (!entry) return;
        this.ensureAudio();

        if (status === 0x90 && d2 > 0) {
            entry.mod.noteOn(d1, d2);
        } else if (status === 0x80 || (status === 0x90 && d2 === 0)) {
            entry.mod.noteOff(d1);
        } else if (status === 0xe0) {
            entry.mod.pitchBend(d1 | (d2 << 7));
        } else if (status === 0xd0) {
            entry.mod.channelPressure(d1);
        } else if (status === 0xb0 && d1 >= CC_FIRST &&
                   d1 < CC_FIRST + entry.mod.params.length) {
            var param = entry.mod.params[d1 - CC_FIRST];
            var value = param.min +
                Math.round((d2 / 127) * (param.max - param.min));
            entry.mod.setParam(param.id, value);
            this.updateKnob(param.id, value);
        }
    };

    TinySynthApp.prototype.updateKnob = function (id, value) {
        var knobs = document.querySelectorAll('#paramsSection pad-knob');
        var entry = this.current();

        if (!knobs[id]) return;
        knobs[id].setAttribute('value', String(value));

        var word = knobs[id].parentElement.querySelector('.knob-word');
        if (word && entry) word.textContent = entry.mod.paramWord(id, 8);
    };

    /* ------------------------------------------------------------ menus -- */

    TinySynthApp.prototype.toggleMenu = function () {
        document.getElementById('menuOverlay').classList.toggle('active');
        document.getElementById('menuPanel').classList.toggle('active');
    };

    TinySynthApp.prototype.closeMenu = function () {
        document.getElementById('menuOverlay').classList.remove('active');
        document.getElementById('menuPanel').classList.remove('active');
    };

    TinySynthApp.prototype.showCredits = function () {
        this.closeMenu();
        document.getElementById('creditsOverlay').classList.add('active');
        document.getElementById('creditsModal').classList.add('active');
    };

    TinySynthApp.prototype.closeCredits = function () {
        document.getElementById('creditsOverlay').classList.remove('active');
        document.getElementById('creditsModal').classList.remove('active');
    };

    window.app = new TinySynthApp();
})();
