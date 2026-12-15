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
microphone), the four presets, the parameters of the current one, **live meters**,
and a command log. It runs nothing on its own: every button is one
`speechfit-ctl` call, so the window and the terminal can never disagree about what
is enabled.

```bash
bin/gui-build                 # -> build/speechfit-gui (builds in the image
                              #    container when this host has no Qt6 -devel)
bin/gui-test                  # build + tests + two offscreen renders
bin/gui-meters-shot out.png   # the window with live meters (real plugin + tone)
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

## The meters

The plugin publishes what the chain is doing into one small file per chain class
(`$XDG_RUNTIME_DIR/speechfit-meter-sink`, `…-mic`; `$SPEECHFIT_METER` overrides),
and the window maps that file and reads it 20 times a second. Nothing extra is
captured, no audio is processed twice, and the numbers come from the same code
that is filtering your audio.

| row | what it is |
|---|---|
| in / out | RMS level entering the chain and leaving it, with peak-hold ticks |
| gate | what the downward expander is removing |
| comp | the compressor's gain reduction (makeup excluded) |
| de-ess | sibilance shelf reduction |
| limiter | the brickwall limiter's gain reduction |

Marks on the level rows: the preset's compressor threshold on `in`, the limiter
ceiling on `out`. The pane's chip says which of four states it is in — `live`,
`silent` (the chain is running, nothing is playing), `stalled` (the plugin stopped
publishing: the chain went away), `chain stopped` (the plugin unloaded, the file
still says active = 0) — and `no meters` when there is no file at all, which is
also the state before the new plugin has been reloaded into PipeWire.

Every reduction row shows **two** numbers: a bar for the average gain over the
publish window, weighted by the energy that went through the stage, and a thin
tick for the worst sample in it. Both are needed: an expander whose detector sees
a periodic waveform dips hard at the zero crossings (the peak tick reaches the
floor at 1 kHz) while removing almost no energy from the tone — the average is
the audible effect, the tick is the truth, and a meter showing either one alone
would be lying in one direction or the other. `make test` proves these numbers on
real audio: `tools/meter_check.c` loads `speechfit.so` in a LADSPA host, drives
tones through it and checks what it published.

The pane also compares the running chain with the config on disk: the plugin
publishes the parameters it was given (from `activate()`, before any audio), so a
config whose control index lands on the wrong port shows up as
`config mismatch — control 7 is -22 in the config, the chain is running 3.5`
instead of silent wrongness. `tools/meter_read FILE --all` prints the same thing
from a terminal.

## The config is checked in a real host, not against itself

`control = { N = v }` addresses a control by its *index*, and filter-graph numbers
a plugin's control ports 0..n-1 in port order — not by LADSPA port number. Writing
port indices (4..20) put every value four controls too far and had the last three
rejected (`control '18' can not be set` in the journal), so all four presets ran
the same clamped nonsense. A unit test cannot see that: it would have to reuse the
same wrong assumption.

`bin/chain-check` starts a **private** PipeWire — its own runtime dir and socket,
`mock` target, nothing of the session touched — with a config from
`speechfit --emit-conf`, then checks the host accepted every control and built
them in the order the config writes them.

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

`make test` is the whole non-Qt suite, and it deliberately runs the real things
rather than fakes: `tools/emit_check` (every value the config writes, against the
preset table — 32 checks), `tools/meter_check` (31 checks, a real LADSPA host, real
tones), `bin/tone-check` (how much the chain adds to a pure tone), `bin/ctl-check`
(the ctl script in its dry run), `bin/chain-check` (a generated config in a private
PipeWire). The window's tests are `bin/gui-test`.

## Layout

```
src/speechfit_dsp.[ch]   DSP core (biquads, gate, compressor, limiter)
src/speechfit_ladspa.c   LADSPA wrapper: speechfit_stereo (19001), speechfit_mono (19002)
src/speechfit_cli.c      CLI: file/pipe mode, --emit-conf, presets
src/speechfit_presets.h  the four preset tables (single source of truth)
src/ladspa_min.h         vendored LADSPA header (32-bit port descriptors!)
src/gui/                 the window: Qt6/QML, CMakeLists.txt at the repo root
                         ctl.* talks to speechfit-ctl, meter.* reads the plugin's file
bin/speechfit-ctl        on/off/preset/retarget/status for the PipeWire chain
bin/ctl-check            runs speechfit-ctl in its dry run: does it do what it says?
bin/gui-build            build the window (in the image container if needed)
bin/gui-test             the window's tests plus two offscreen renders
bin/gui-meters-shot      a render with live meters: real plugin, real tone
bin/chain-check          loads a generated config in a private PipeWire and checks it
bin/tone-check           renders a pure tone through the chain: how much does it add?
tools/emit_check         every value the config writes, against the preset table
tools/meter_check        proves the meters on real audio via a LADSPA host
tools/meter_read         prints what a running chain published (--all for prose)
tools/sample_trace       measures the detector time constants (see the gotchas)
```

## Gotchas learned the hard way

- **A script that rejects its own positional argument makes the UI look broken.**
  `speechfit-ctl preset NAME` is what the window sends when a preset row is
  clicked, and the argument loop treated anything that was not a `--flag` as an
  unknown option: the command died with `unknown option call` before it wrote
  anything. So a click changed nothing, the preset stayed where it was, and it
  looked like the window ignoring input. Every window test passed anyway, because
  they inject a stub script that accepts any argument at all — a stub cannot
  disagree with the caller. `bin/ctl-check` (and the window's last test) run the
  *real* script instead, through `SPEECHFIT_CTL_DRYRUN=1`: the config and state
  files are written for real, and everything that would touch the session is
  printed instead of run, so `on`/`preset`/`off` can be exercised without
  restarting anyone's PipeWire.

- **`ms_coef()` returned a retention where a rate was needed — every declared time
  constant ran ~48× fast, and it put −23 dBc of distortion on everything.**
  `exp(-1/t)` is the fraction of a step that *survives* one sample of a one-pole
  with time constant `t`; the callers do `env += (target - env) * ms_coef(...)`,
  which needs `1 - exp(-1/t)`. With the retention, the gate's and compressor's
  detectors moved ~98 % of the way in a single sample: the compressor's gain
  followed the *waveform* rather than its envelope, so it gain-modulated a steady
  tone at the tone's own frequency. Measured on a pure 1 kHz tone at −20 dBFS
  (`bin/tone-check`): 3rd harmonic −23.3 dBc, total junk −21.4 dBc — about 7 % THD,
  audible as grit on everything, and **invisible to every level-based test**.
  Fixed; the same measurement is now −76.1 dBc / −73.6 dBc, and `bin/tone-check`
  fails if the chain starts adding more than −60 dBc to a signal it should leave
  alone. Fixing it means the presets now sound different from how they were
  tuned — the envelope attack of the compressor is real 8 ms instead of one
  sample — so their gain staging is worth revisiting by ear.
- **Measure a detector with a step, not a tone.** An envelope chasing a tone's
  `|x|` ripples at twice the tone's frequency; a tone probe with `tools/sample_trace`
  read 2× the declared constant for a perfectly correct filter (and 17 ms for an
  8 ms attack). A level step gives one constant target, and the high-pass has to be
  off for it or the step never reaches the compressor's detector. The same trap
  hides a broken detector: chasing a near-zero target with a retention coefficient
  looks like a fast, healthy envelope.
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
