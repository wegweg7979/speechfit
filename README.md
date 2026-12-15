# SpeechFit — a speech-optimised compressor + limiter for any audio on the system

A small DSP plugin plus a CLI. Two ways to use it:

1. **System-wide, live** — a LADSPA plugin loaded into a PipeWire filter chain.
   Every app's audio (or your mic) runs through it, with no per-app setup.
2. **Offline / any file** — `speechfit in.mp3 out.wav` for anything ffmpeg reads.

Both paths share one DSP core, and produce **bit-identical** output.

## The chain (why it helps speech)

| stage | setting (preset `speech`) | purpose |
|---|---|---|
| downward expander | −55 dBFS, 1.5:1, −18 dB range | tames room hiss between phrases |
| high-pass | 85 Hz, 4th-order Butterworth | kills rumble, plosive boom, DC |
| mid cut | −2 dB @ 240 Hz | removes boxiness/mud |
| presence | +3.5 dB @ 2.8 kHz, Q 1.0 | the intelligibility band |
| clarity | +2 dB @ 5.5 kHz | consonant definition |
| de-esser | dynamic shelf @ 6.5 kHz, up to −5 dB | stops the presence lift turning sibilant |
| compressor | −22 dBFS RMS, 3:1, 8 ms / 120 ms, 6 dB soft knee, +6 dB makeup | equalises loud/quiet talkers, stays transparent on peaks |
| limiter | brickwall −1.5 dBFS, 5 ms look-ahead, sliding-window max | guarantees no clipping |

Latency added: **5 ms** (limiter look-ahead only). Measured: slope 1.00 below
threshold, 0.34 above (3:1 ≈ 0.333), output peak never exceeds the ceiling.

## Use

```bash
speechfit-ctl on                 # enable system-wide output chain (preset speech)
speechfit-ctl on --media mic     # enable the enhanced microphone source instead
speechfit-ctl preset call        # switch preset on a live chain
speechfit-ctl off                # remove it, restore the hardware default sink
speechfit-ctl status

speechfit --list                 # presets
speechfit -p call --params       # what a preset actually does
speechfit talk.mp3 talk-fixed.wav            # offline, any format
speechfit noisy.wav clean.opus -p noisy --stats
speechfit --raw < in.f32 > out.f32          # f32le interleaved pipe
```

Overrides for offline work: `--hpf --mud --presence --presence-hz --clarity
--deess --deess-thr --threshold --ratio --attack --release --makeup --knee
--gate --gate-ratio --gate-range --ceiling`.

## The window (`speechfit-gui`)

A small Qt6/QML front end for the same `speechfit-ctl` — two tiles (output and
microphone), the four presets, the parameters of the current one, and a command
log. It runs nothing on its own: every button is one `speechfit-ctl` call, so the
window and the terminal can never disagree about what is enabled.

```bash
bin/gui-build                 # -> build/speechfit-gui (builds in the image
                              #    container when this host has no Qt6 -devel)
bin/gui-test                  # build + tests + an offscreen render of the window
build/speechfit-gui           # the window
build/speechfit-gui --status  # one line, for scripts
build/speechfit-gui --json    # the same state as JSON
make install-gui              # -> ~/.local/bin + launcher entry + icon
```

Keys: `O` output chain, `M` microphone chain, `1`–`4` preset, `R` re-read the
state, `L` command log, `Q`/`Esc` quit. `--ctl PATH` / `--bin PATH` point it at
other copies of the two tools (that is what the tests use, so no test can restart
your PipeWire), and `--shot FILE` renders the window offscreen for docs.

Switching a preset or enabling a chain restarts PipeWire: audio drops for about
2 s, which the window says while it is happening. `Remove` takes both chains off,
because `speechfit-ctl off` is one command — the window does not pretend to have
a per-media version of it.

## Build / install

```bash
make                 # speechfit + speechfit.so
make install         # -> ~/.local/bin, ~/.local/lib/ladspa
```

The window is a separate CMake/Qt6 project in the same repo:

```bash
make gui             # = bin/gui-build
make install-gui     # -> ~/.local/bin/speechfit-gui, launcher entry, icon
```

Needs only a C compiler for the DSP, the CLI and the plugin. The window needs Qt6
at build time — `bin/gui-build` builds it inside the image in a container when
this host has no Qt6 development files. No rpms, nothing layered onto the OS
image; the plugin is a userland `.so` and the chain config lives in
`~/.config/pipewire/pipewire.conf.d/90-speechfit-sink.conf`, so it comes back
after every login/update.

## Layout

```
src/speechfit_dsp.[ch]   DSP core (biquads, gate, compressor, limiter)
src/speechfit_ladspa.c   LADSPA wrapper: speechfit_stereo (19001), speechfit_mono (19002)
src/speechfit_cli.c      CLI: file/pipe mode, --emit-conf, presets
src/speechfit_presets.h  the four preset tables (single source of truth)
src/ladspa_min.h         vendored LADSPA header (32-bit port descriptors!)
src/gui/                 the window: Qt6/QML, CMakeLists.txt at the repo root
bin/speechfit-ctl        on/off/preset/retarget/status for the PipeWire chain
bin/gui-build, bin/gui-test   build and test the window
tools/                   development harnesses (not installed)
```

## Gotchas learned the hard way

- **LADSPA port descriptors are 32-bit here.** Declaring them `unsigned long`
  makes PipeWire's filter-graph host read every second slot and map
  "Highpass Hz" as an audio output. `src/ladspa_min.h` pins them to `int`.
- **The chain only exists after PipeWire restarts.** Enabling rewrites the
  config and restarts `pipewire`/`pipewire-pulse`/`wireplumber`; audio drops for
  ~2 s.
- **The filter-chain playback side needs `node.target`.** If it is left unset
  while the chain's sink becomes the default, the graph can feed itself. The
  ctl script records the hardware sink name at enable time — rerun
  `speechfit-ctl retarget` after switching output devices.
- **Sample rate comes from `instantiate()`**, not the control port. Trusting the
  port would detune the chain when a host leaves it at its default.
- ffmpeg 9's probing can misdetect a Lavf-written float WAV as mpegts; the CLI
  therefore forces the demuxer from the file extension.
