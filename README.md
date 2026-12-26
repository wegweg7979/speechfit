# SpeechFit — a speech-optimised compressor + limiter for any audio on the system

![SpeechFit window](docs/screenshot.png)

A small DSP plugin plus a CLI. Two ways to use it:

1. **System-wide, live** — a LADSPA plugin loaded into a PipeWire filter chain.
   Every app's audio (or your mic) runs through it, with no per-app setup.
2. **Offline / any file** — `speechfit in.mp3 out.wav` for anything ffmpeg reads.

Both paths share one DSP core, and produce **bit-identical** output.

## The chain (why it helps speech)

| stage | setting (preset `speech`) | purpose |
|---|---|---|
| downward expander | −55 dBFS, 1.5:1, −18 dB range, 90 ms hold | tames room hiss between phrases without chopping word tails |
| high-pass | 85 Hz, 4th-order Butterworth | kills rumble, plosive boom, DC |
| mid cut | −2 dB @ 240 Hz | removes boxiness/mud |
| presence | +3.5 dB @ 2.8 kHz, Q 1.0 | the intelligibility band |
| clarity | +2 dB @ 5.5 kHz | consonant definition |
| de-esser | dynamic shelf @ 6.5 kHz, up to −5 dB | stops the presence lift turning sibilant |
| compressor | −22 dBFS, 3:1, 8 ms / 120 ms, 6 dB soft knee, +6 dB makeup | equalises loud/quiet talkers, stays transparent on peaks; attack/release are applied to the gain reduction in dB, so they are the times you read on the knob at any level |
| limiter | brickwall −1.5 dBFS, 5 ms look-ahead, sliding-window max | guarantees no clipping |

Latency added: **5 ms** (limiter look-ahead only). Measured: slope 1.00 below
threshold, 0.34 above (3:1 ≈ 0.333), output peak never exceeds the ceiling.

### `la2a` — a preset that is a piece of hardware

The Teletronix LA-2A has no ratio, attack, release, knee or threshold knob: you
get **Peak Reduction** (side-chain gain, which walks a *fixed* threshold down by up
to 40 dB) and **Gain** (makeup, up to +40 dB). Everything that shapes the sound is
in the T4 optical cell, so that is what the preset copies:

| LA-2A | manufacturer's number | here |
|---|---|---|
| ratio, Compress mode | ~3:1, from the feedback topology (no control) | `comp_ratio 3.0`; `--ratio 10` sits in Limit mode |
| attack | 10 ms average | `comp_attack_ms 10` |
| release | "≈0.06 s for 50 % release, 0.5–5 s for complete release" | 60 ms fast stage, then a 1.5 s tail |
| curve | "compression … gradually increases over the first 10 dB of input rise" | 10 dB soft knee |
| threshold | fixed; Peak Reduction lowers it from 0 to −40 dB | `comp_thresh_db −26` |
| make-up | 0…+40 dB, set after the threshold | +8 dB |
| gate / de-esser | it has neither | gate off, light de-ess |

The two-stage release is the cell's, not a shortcut: the fast stage gives up half
of the reduction, the tail takes the rest. `comp_release_tail_ms` (control 11,
`--release-tail MS`) is that second stage; 0 keeps the single-pole release every
other preset uses. Measured with `tools/sample_trace -p la2a` (reduction measured, not the
detector envelope): **half out after 64.1 ms, within 0.5 dB of rest after
3.94 s** — 61× the time the first half takes, against 3.4× for a single pole,
and inside the hardware's 0.5–5 s window.

### `1176` — the FET peak limiter

The UREI/Universal Audio 1176LN is the other classic: a FET as a voltage-variable
resistor in a **feedback** loop (the sidechain sees the signal after gain
reduction), with four ratio buttons instead of a ratio knob, no threshold at all
(the Input control sets how hard the signal hits a fixed threshold, and higher
ratios also raise that threshold), and the fastest attack of any analog
compressor. The preset takes the manual's vocal starting point: **4:1**, about
**100 µs** attack, and a release in the hardware's 50 ms–1.1 s range.

| 1176LN | manual / UREI figure | here |
|---|---|---|
| ratio | 4:1, 8:1, 12:1, 20:1 buttons; 4:1 moderate compression | `comp_ratio 4`; `--ratio 8/12/20` for the other buttons |
| threshold | fixed, but "higher ratios also raise the threshold" (min limiting input −30 dBm at 4:1, −26 at 8:1, −25 at 12:1, −24 at 20:1) | `comp_thresh_db −24`; raise `--threshold` with higher ratios |
| attack | 20 µs–800 µs; "about 100 µs" for a vocal | `comp_attack_ms 0.1` (100× faster than the LA-2A) |
| release | 50 ms–1.1 s, program-dependent (quick after transients, slower after sustained compression) | two-stage: 80 ms fast stage, then a 400 ms tail |
| knee | soft knee, width not published | `comp_knee_db 6` |
| input / output | Input drives the fixed threshold; Output is makeup | `comp_thresh_db`, `comp_makeup_db 7` |
| gate / de-esser / EQ | it has none | gate off, light de-ess, minimal speech shaping as on the LA-2A |

The release is the same two-stage shape as the T4 cell, just shorter, which is
what the "program dependent" note describes. Measured with `tools/sample_trace
-p 1176`: **half out after 75.9 ms, within 0.5 dB of rest after 1.12 s**, inside
the hardware's 50 ms–1.1 s window. `bin/tone-check 1176` stays under the -60 dBc
limit (junk −83.0 dBc, third harmonic −104.3 dBc), so the 100 µs attack does not
turn the gain into an audio-rate modulator. **All-button mode** (all four ratio
buttons in, 12:1–20:1 with shifting attack/release and added distortion) is not
modelled: the DSP has no coupling between ratio, timing and bias, so "all
buttons" is only a short, aggressive setting here. The DSP's compressor is a
feed-forward detector, so the feedback loop's own flavour (and the FET's
non-linearity) is not replicated either — what carries over is the ratio, the
time constants, the soft knee and the box's tonal role in the chain.

### `cl1b` — the optical/tube CL 1B

The Tube-Tech CL 1B is the modern optical answer to the LA-2A: a low-distortion
opto gain-reduction element after the input transformer, followed by an all-tube
push-pull amplifier (the signal path never touches a semiconductor). Unlike the
LA-2A it has real knobs, and the manual publishes their ranges: ratio 2:1–10:1,
attack 0.5–300 ms, release 0.05–10 s, threshold +20 to −40 dBu, gain off to
+30 dB. It also has an attack/release select switch — **Fixed** (1 ms / 50 ms),
**Manual**, and **Fix/man** (fixed fast attack; a 50 ms release right after a
peak, then the manual release time takes over — a program-dependent slope).
The manual's suggested vocal setting is *Standard Compression*: 4–5 dB of
compression, Manual, Attack 2 o'clock, Release 10 o'clock, Ratio 10–2 o'clock;
the designer calls quick attack/release at ~2:1 his vocal choice.

| CL 1B | manual figure | here |
|---|---|---|
| ratio | continuously 2:1–10:1 | `comp_ratio 2.5` (10–2 o'clock is barely above the 2:1 minimum) |
| threshold | +20 … −40 dBu; "the point where the gain is reduced by 1 dB" | `comp_thresh_db −24` |
| attack | 0.5–300 ms; 2 o'clock on the log pot ≈ 60 ms | `comp_attack_ms 60` — slow and open, consonants pass |
| release | 0.05–10 s; 10 o'clock ≈ 2.5 s; Fix/man = fast release then manual release | two-stage: 50 ms fast stage (the fixed release), then a 2500 ms tail (the manual release) |
| knee | not published | `comp_knee_db 8` (between speech's 6 and the LA-2A's 10) |
| gain | off…+30 dB, after the gain-reduction circuit | `comp_makeup_db 6` |
| gate / de-esser / EQ | none | gate off, light de-ess, minimal shaping as on the LA-2A |

Measured with `tools/sample_trace -p cl1b`: **attack 65.3 ms** (declared 60 ms,
detector lag included), **half out after 52.5 ms, within 0.5 dB of rest after
5.98 s** — inside the hardware's 10 s maximum, and the fast-first/slow-tail
shape is the Fix/man slope. `bin/tone-check cl1b`: junk −83.0 dBc, third
harmonic −116.9 dBc (limit −60). The DSP is a feed-forward detector, so the opto cell
and tube stage themselves are not modelled — what carries over is the slow
attack, the very long two-stage release and the gentle 2.5:1 curve.

## Use

```bash
speechfit-ctl on                 # enable system-wide output chain (preset speech)
speechfit-ctl on --media mic     # enable the enhanced microphone source instead
speechfit-ctl preset call        # switch preset on a live chain
speechfit-ctl bypass             # true bypass, no restart (use = back in; --media mic too)
speechfit-ctl latency 256        # pin the graph quantum live (latency auto releases)
speechfit-ctl sources|sinks      # selectable input sources / output sinks
speechfit-ctl input NAME         # tap that source through the sink chain (input system = default)
speechfit-ctl input NAME --media mic   # choose which microphone the mic chain captures
speechfit-ctl output NAME        # play the sink chain to that sink
speechfit-ctl off                # remove it, restore the hardware default sink
speechfit-ctl status

speechfit --list                 # presets
speechfit -p call --params       # what a preset actually does
speechfit talk.mp3 talk-fixed.wav            # offline, any format
speechfit noisy.wav clean.opus -p noisy --stats
speechfit --raw < in.f32 > out.f32          # f32le interleaved pipe
```

The emitted chains request `node.latency = "256/48000"` by default (~5.3 ms;
`$SPEECHFIT_LATENCY` frames, `0` disables). Sink-chain input `system` (default)
presents `speechfit.sink`; any other input taps that Pulse source through the
chain to the output sink, leaving the default sink alone. A source whose name
ends in `.monitor` is a sink monitor, and it is emitted the way WirePlumber
links it without the Pulse layer: the `.monitor` node name only exists inside
pipewire-pulse, so the suffix is stripped, the sink itself becomes
`target.object` and `stream.capture.sink = true` turns the link into a tap (a
microphone stays a plain `target.object`). An input/output selected while the
chain is *not* installed is only recorded in the state file — nothing is
written and nothing restarts — so the window's pickers stay usable with the
chain idle; it takes effect at the next `on`. In source mode,
bypass mutes the processed output; for the mic chain, bypass makes the raw
microphone the default source again (and moves recordings onto it) —
`use --media mic` routes them back through the enhanced mic. Input/output
changes restart PipeWire to apply, but re-selecting what is already selected is
a no-op, and `off` only restores the hardware default sink when the sink chain
was in `system` mode (source mode never owned it). The window footer has
matching **in:/out:/mic** pickers. While `speechfit_stereo` is a hururack
slot the rack owns the sink chain's routing: the **in:/out:** pickers and
refresh are disabled and dimmed with a `slot N — in/out follow the chain
(routing is set in hururack)` hint, and `speechfit-ctl input|output|retarget`
selections refuse (exit 1, nothing written, no restart) and
point at `hururack-ctl input|output` — bare reads and `status` are
unaffected. The lock is media-aware: `--media mic` selections are accepted
while racked (the mic chain is speechfit's own `90-speechfit-mic.conf`,
independent of the rack), matching the still-live **mic:** picker, whose
input *selection* via the ctl is likewise accepted.

### The live quantum pin and the latency request

- **`node.latency` is a request, not a guarantee.** `speechfit --emit-conf`
  writes `node.latency = "<SPEECHFIT_LATENCY>/48000"` into both ends of the
  chain (default 256 frames ≈ 5.3 ms at 48 kHz; `0` emits nothing and leaves
  PipeWire's default quantum, 1024). The request is honoured while the graph
  runs — the same chain shape measured in a private-host A/B for the sibling
  rack (hururack, the reference for this work) had the daemon log
  `new quantum:1024->256`, and no quantum change at all with the request
  disabled — but the driver owns the quantum, and it is unmeasured on the live
  graph here, so read it back rather than trust the config: `pw-top`'s QUANT
  column, or `keep quantum:` lines in the daemon log with `PIPEWIRE_DEBUG=4`.
  Smaller is not free: every block must finish its DSP inside one quantum, so a
  heavy chain can xrun at 256 where 512/1024 is clean.
- **Live quantum pin** (`speechfit-ctl latency 256` / `latency auto`): sets
  `clock.force-quantum` in PipeWire's settings metadata
  (`pw-metadata -n settings`), session-wide and immediate, cleared by
  `latency auto` or a PipeWire restart. Useful to A/B a quantum without
  re-emitting the chain; it also applies while bypassed. It needs `pw-metadata`
  (`pipewire-utils`) — on an image without it the command says which package is
  missing instead of blaming PipeWire, and `SPEECHFIT_LATENCY` at emit time is
  the persistent way to set the quantum instead.
- **Source-mode bypass needs the node id.** With a source input selected there
  is no default-sink routing to move, so bypass mutes `speechfit.playback` by
  id. The id comes from `wpctl status -n` (then `wpctl inspect -n`, then
  `pw-dump` when it exists) — `wpctl inspect` takes an id only in WirePlumber
  0.5.x, and `pw-dump` belongs to `pipewire-utils`, which a minimal bootc image
  does not carry. On a host where none of the three works, source-mode
  `use`/`bypass` fail with "speechfit.playback node not found" instead of
  silently doing nothing.

Overrides for offline work: `--hpf --mud --presence --presence-hz --clarity
--deess --deess-thr --threshold --ratio --attack --release --release-tail
--makeup --knee --gate --gate-ratio --gate-range --ceiling`.

### Adjustable presets and stored overrides

Every preset can be adjusted. The values saved for `user` live in
`$XDG_CONFIG_HOME/speechfit/user.preset`; an adjusted built-in preset saves to
`$XDG_CONFIG_HOME/speechfit/presets/<name>.preset` (same `key = value` format).
The CLI loads the matching file on top of the compiled-in table row for every
mode — `--params`, `--emit-conf`, file processing, `speechfit-ctl preset NAME`,
`--get-values`, and the window — so the live chain always runs the numbers you
saved. **reset** (`--reset-preset`) drops the override and the built-in values
are back.

```bash
speechfit --preset user --params                    # what it currently does
speechfit --preset user --threshold -26 --ratio 4 --save-user
                                                    # save a change; values out
                                                    # of range are refused
speechfit --preset la2a --hpf 95 --save-preset      # adjust a built-in preset
speechfit --preset la2a --reset-preset              # back to the built-in values
speechfit --get-user                                # the effective key = value lines
speechfit --preset la2a --get-values                # any preset's values, same format
speechfit-ctl preset user                           # switch the live chain to it
```

The controls live on the main page, in the middle of the window, and follow the
preset that is selected: picking a preset in the dropdown loads its values via
`--get-values` and its knobs, sliders and switches are live for every preset. A
stage the preset switches off — the gate on `la2a`/`1176`/`cl1b`, the two-stage
release on `speech`/`call`/`gentle`/`noisy`, or the de-esser when its amount is
0 — shows its switch off and its controls greyed out. The seven tone settings
are **knobs** (drag up/down, or use the wheel), the compressor and gate/limiter
settings are **sliders**, and the switchable stages are **switches** — *de-ess*
(off stores `deess = 0`), *two-stage release* (off stores `release_tail = 0`)
and *gate* (off stores `gate = -90`, which disables the expander); turning a
switch back on restores its last value. Each control shows its value beside it.
**reload** re-reads the selected preset's stored values, **save** writes them
(and re-applies at once when that preset is the live one), **reset** drops the
stored override and reloads the built-in values.

## The window (`speechfit-gui`)

A small Qt6/QML front end for the same `speechfit-ctl` — chain buttons (output,
microphone, route) in the footer bar like the other plugin windows, the preset **dropdown** showing the active preset and its summary,
the **user-preset controls** (knobs, sliders and switches) in the middle,
**live meters** along the bottom, and a command log. It runs nothing on its own: every button is one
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
2 s, which the window says while it is happening. Clicking an on-chain button in the footer (`output: on`, `mic: on`) takes both chains off,
because `speechfit-ctl off` is one command — the window does not pretend to have
a per-media version of it.

### In the hururack rack

When `~/Work/hururack`'s filter chain has a `speechfit_stereo` slot, the window
detects it (`hururack --slot-of speechfit_stereo`) and drives the rack:

- The **footer output button** drives the rack's speechfit slot (the idle status names the rack slot), on/off state from
  `hururack-ctl status`, routing through `rack.sink`. Toggling it runs
  `hururack-ctl on|off`; Route / To-hardware run `hururack-ctl use|unuse`;
  retarget runs `hururack-ctl retarget`. The rack's own window (`hururack-gui`)
  has an **edit** button on the speechfit slot that opens this one.
- Choosing or saving a **preset** writes all 18 effect controls into that slot
  in LADSPA control-port order in one `hururack set SLOT …` call (the rack state
  is then the source for restarts) and, when the rack chain is installed, runs
  `hururack-ctl reload` — a PipeWire restart, the same cost the standalone
  preset switch has. `speechfit-ctl preset` is not used in rack mode (it would
  rewrite `90-speechfit-sink.conf` and fight the rack).
- The chosen preset name is remembered in
  `$XDG_STATE_HOME/speechfit/rack-preset`; startup reads it back.
- The **footer mic button** still uses its own `speechfit-ctl … --media mic`
  chain, independent of the rack's sink chain (its config is
  `90-speechfit-mic.conf`, which the rack's `on` guard does not block).
- While racked, the footer **in:/out:** pickers and refresh are
  disabled/dimmed with a `slot N — in/out follow the chain (routing is set
  in hururack)` hint (the rack owns routing; use `hururack-ctl
  input|output`), and `speechfit-ctl input|output|retarget` sink-media
  selections refuse likewise. The mic picker stays live — the mic chain is
  independent of the rack, and its `--media mic` ctl selections are
  accepted on the same terms.
- The rack's generic sliders also edit the same slot; both tools write
  `rack.conf`, and a rack reload picks up whatever is stored.
- No rack slot → the window behaves exactly as before (its own sink/mic
  configs via `speechfit-ctl`).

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
preset table — 69 checks, including a sink-monitor input becoming the native tap
and node names staying escaped), `tools/meter_check` (35 checks, a real LADSPA
host, real tones), `bin/tone-check` (how much the chain adds to a pure tone),
`bin/ctl-check` (the ctl script in its dry run, with a fake pactl/wpctl/pw-metadata
on PATH so no check can depend on this host's devices or touch the session),
`bin/chain-check` (a generated config in a private PipeWire, plus the
monitor-tap emission shape). The window's tests are `bin/gui-test`.

## Layout

```
src/speechfit_dsp.[ch]   DSP core (biquads, gate, compressor, limiter)
src/speechfit_ladspa.c   LADSPA wrapper: speechfit_stereo (19001), speechfit_mono (19002)
src/speechfit_cli.c      CLI: file/pipe mode, --emit-conf, presets
src/speechfit_presets.h  the preset tables (single source of truth)
src/speechfit_user.c     preset files: user.preset + built-in overrides, range check
src/glue/                vendored glue_shared (the huru family's mmap/seqlock,
                         copied from huruverb/glue so speechfit builds standalone)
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
tools/user_check         preset files: save, reload, bad lines, overrides & reset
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
- **A run of preset changes used to take the session's audio with it — and it was
  never a crash.** systemd rations starts per unit: `StartLimitBurst=5` inside
  `StartLimitIntervalSec=10 s`, and `man systemd.unit` is explicit that this
  applies "to all kinds of starts (including manual), not just those triggered by
  the `Restart=` logic". Every preset change is one `systemctl --user restart` of
  three units, so clicking through the presets in ~10 s reaches the limit — and
  then systemd *refuses* to start PipeWire ("start request repeated too quickly").
  No process segfaults and no core is written: the restart job fails, all three
  units stay stopped, and every sound in the session goes with them, volume keys
  included, because those talk to WirePlumber. `speechfit-ctl` now
  `reset-failed`s the three units before each restart (that command zeroes the
  counter), keeps a 2.1 s floor between restarts so a run of clicks is not a burst
  at all, retries once after another flush, and then checks `is-active` on every
  unit instead of trusting the exit code. `bin/ctl-check` asserts both halves, and
  the dry run prints the flush so the behaviour is visible without restarting
  anything.
- **The filter-chain playback side needs `node.target`.** If it is left unset
  while the chain's sink becomes the default, the graph can feed itself. The
  ctl script records the hardware sink name at enable time — rerun
  `speechfit-ctl retarget` after switching output devices.
- **Sample rate comes from `instantiate()`**, not the control port. Trusting the
  port would detune the chain when a host leaves it at its default.
- ffmpeg 9's probing can misdetect a Lavf-written float WAV as mpegts; the CLI
  therefore forces the demuxer from the file extension.
- **The compressor's ballistics lived in the wrong domain.** Attack and
  release smoothed the *squared detector envelope*, before the static curve.
  In the amplitude domain the attack ran at about half its declared time
  (63 % of a squared step is 79 % of an amplitude step), and the release
  stretched with how far the signal sat above threshold, because the curve
  sits between the envelope and the gain. `tools/sample_trace` measured the
  envelope and reported the declared numbers back — it was checking the
  detector against itself. The detector is now a fast, fixed smoothing (a
  fraction of the declared times, so slow optical presets keep their
  programme averaging), and attack/release smooth the gain reduction in dB:
  the declared attack is the time the reduction takes to reach 63 % of its
  target at any level, which is what `sample_trace` now measures. Steady-tone
  levels moved by at most ~0.4 dB (A/B against the previous DSP on tones and
  synthetic speech bursts); the tone-check junk fell from −64…−83 dBc to
  about −83 dBc on every preset, because the gain no longer follows the
  detector's residual ripple anywhere near as directly.
- **The limiter's window expired the peak it was about to limit.** The
  sliding window dropped samples `<= t - delay`, so at the moment a sample
  was written out, that sample itself was no longer in the window: an
  isolated peak never limited itself, and only the final hard clamp kept it
  under the ceiling — one clipped sample per transient. Sustained tones
  could not show it (the window always held the *next* peak). The window is
  now inclusive, the gain attack is smoothed over the look-ahead instead of
  snapping in one sample (a step of gain is a click, one look-ahead before
  the transient), and the residual safety clip is a soft shoulder bounded by
  the ceiling. `tools/sample_trace` probes exactly this: one hot sample in a
  steady tone must come out under the ceiling *and* leave no gain step
  outside the impulse itself; `tools/meter_check` asserts the ceiling part
  through the real plugin.
- **The de-esser redesigned its shelf coefficients once per host block.**
  Smoothing ran in 32-sample sub-blocks but the new target was designed only
  at the `sf_process()` boundary — up to a whole PipeWire quantum late, and
  then as a coefficient step mid-stream. It is now a parallel mix: a static
  max-cut shelf designed in `sf_apply()`, crossfaded by a scalar that follows
  the sibilance envelope per sample. No coefficient moves while audio runs.
- **LADSPA hint ranges silently clamped preset values — on one path only.**
  The control-port path does not clamp to the hints, but the live-parameter
  path does (`read_live`), and hosts may clamp too. Comp Attack's hint floor
  was 0.5 ms while the 1176 preset asks for 0.1 ms, so a preset applied live
  ran a 5× slower attack than the same preset from the config or the CLI;
  makeup, threshold and gate ranges had the same class of mismatch against
  the user-preset ranges. The hints now contain every value the presets and
  saved user presets can carry, and `tools/live_check` reads the applied
  attack back out of the meter file to prove the live path took 0.1 ms.
- **One live-parameter file served both chains.** The sink and mic instances
  read the same shared block, so `speechfit-ctl preset` for one chain retuned
  the other as a side effect — and at the next restart the mic's config (with
  its own preset) disagreed with what had been running. The files are per
  media now, like the meter files: the mic chain reads
  `speechfit-<uid>-mic.shared`, the sink keeps the legacy
  `speechfit-<uid>.shared`, `--live` honours `--media`, and the ctl script's
  mic branch passes it. `tools/meter_check` asserts both classes open their
  own file.
- **`bin/chain-check` passed vacuously when pipewire was missing.** No
  process meant no log, hence no "can not be set" — the first check read as a
  pass for a host that never ran. It now fails loudly if pipewire is absent
  or exits before loading the chain.
- **The tools an "obvious" implementation reaches for are not on a minimal
  image.** `pipewire-utils` (pw-dump/pw-cli/pw-top/pw-metadata) is not
  installed here, and Fedora's WirePlumber 0.5.19 rejects `wpctl inspect -n`
  ("Error: Unknown option -n"), so source-mode `use`/`bypass` died with
  "speechfit.playback node not found" — while `pw-metadata` blamed PipeWire for
  being down when it was plainly up. The node id now comes from `wpctl status
  -n` (the one listing every WirePlumber has) with the other two routes as
  fallbacks, `latency` names the missing package, and `bin/ctl-check` asserts
  both against stub `wpctl`/`pw-metadata` bins that reproduce this image —
  including the muted-id lookup that makes `status` report `bypassed: yes`.
- **A widget's own write kills a QML binding.** The in/out ComboBoxes bound
  `currentIndex: model.indexOf(label)`; ComboBox assigns `currentIndex` itself
  on activation, which destroys that binding for good, so a failed switch or a
  change made from the terminal could never be reflected back — and two devices
  can share a description, making the label ambiguous. The model exposes
  `inputIndex`/`outputIndex` (and `micIndex`) derived from the raw name plus
  `inputRaw`, the QML binds them through a `Binding` object with
  `restoreMode: Binding.RestoreNone`, and `tests/qml_wiring_tests.cpp` proves
  the picker re-syncs after a JS assignment by doing exactly that.
- **Selecting a device while the chain is off must not install it.** `output`
  (and `input`) wrote the config unconditionally, which enabled the chain and
  restarted PipeWire ~2 s behind the caller's back — the window's pickers did
  that with the chain idle. The choice is now recorded in the state file and
  nothing else happens; re-selecting what is already selected is a no-op, and
  `off` only restores the hardware default sink when the chain actually owned
  it (`system` mode).
