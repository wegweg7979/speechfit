/* speechfit_presets.h - tuned parameter sets, shared by the CLI and the
 * PipeWire config emitter so both always agree.
 *
 * Use as:
 *   #define X(name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max,
 *                 deess_thr, thr, ratio, att, rel, rel_tail, makeup, knee,
 *                 gate_thr, gate_ratio, gate_range, ceil) {...},
 *   static const Preset p[] = { SF_PRESETS(X) };
 */
#ifndef SPEECHFIT_PRESETS_H
#define SPEECHFIT_PRESETS_H

typedef struct {
    const char *name;
    const char *desc;
    float hpf_hz, mud_db, pres_hz, pres_db, clar_db;
    float deess_max_db, deess_thresh_db;
    float comp_thresh_db, comp_ratio, comp_attack_ms, comp_release_ms,
          comp_release_tail_ms, comp_makeup_db, comp_knee_db;
    float gate_thresh_db, gate_ratio, gate_floor_db;
    float lim_ceiling_db;
} Preset;

/* shared frequencies used by every preset */
#define SF_MUD_HZ     240.0f
#define SF_CLAR_HZ   5500.0f
#define SF_DEESS_HZ  6500.0f
#define SF_LIM_LOOK     5.0f
/* Limiter gain release (dB-domain). 50 ms rather than the old 30 ms linear
 * release: in the dB domain it is a constant dB rate, and 30 ms was fast
 * enough to modulate low-frequency programme audibly. */
#define SF_LIM_REL     50.0f

/* comp_release_tail_ms is the second stage of a two-stage release: the gain comes
 * back fast (comp_release_ms) until half of the reduction is recovered, then
 * slowly (this). 0 keeps the single-pole release every earlier preset had.
 *
 * "la2a" is the Teletronix LA-2A as a leveling amp, from the manufacturer's own
 * numbers: no ratio control (about 3:1 in Compress, the feedback topology sets
 * it), 10 ms average attack, "approximately 0.06 seconds for 50% release, 0.5 to
 * 5 seconds for complete release" -- that two-stage decay is the T4 cell, so it
 * is 60 ms + 1.5 s here. The compression curve bends in over about the first
 * 10 dB of input rise, which is the 10 dB knee. Peak Reduction is not a ratio or
 * a threshold on the hardware, it is side-chain gain that walks the (fixed)
 * threshold down by up to 40 dB, so the equivalent here is comp_thresh_db; Gain
 * is makeup, up to +40 dB, and is set after the threshold. The LA-2A has no gate
 * and no de-esser, so the gate is off (<= -89 dB) and the tonal shaping is kept
 * to what a leveler needs. Use --ratio 10 to sit in its Limit mode.
 *
 * "1176" is the UREI/Universal Audio 1176LN peak limiter as a compressor, from
 * the manufacturer's own manual: a FET (voltage-variable resistor) in a feedback
 * loop, so the sidechain sees the signal *after* gain reduction. No ratio knob --
 * four buttons: 4:1 (moderate compression), 8:1 (severe), 12:1 (mild limiting),
 * 20:1 (hard limiting) -- and no threshold: the Input control sets how hard the
 * signal hits a fixed threshold, and the higher ratios also raise that threshold
 * (UREI's table: input at minimum limiting threshold -30 dBm at 4:1, -26 at 8:1,
 * -25 at 12:1, -24 at 20:1). This row is the 4:1 vocal starting point; use
 * --ratio 8/12/20 and raise --threshold a few dB to sit in the other buttons.
 * Attack 20 us .. 800 us ("about 100 us" for a vocal in UA's own instructions)
 * is 0.1 ms here -- 100x faster than the LA-2A's 10 ms, which is the point. The
 * release is 50 ms .. 1.1 s and program-dependent (quicker after transients,
 * slower after sustained heavy compression), so it is two-stage like the T4
 * cell but shorter: 80 ms to give up half the reduction, then a 400 ms tail.
 * Soft knee per the manual, but no published width: 6 dB, half the LA-2A's 10 dB.
 * The 1176LN has no gate, no de-esser and no EQ; the gate is off (<= -89 dB) and
 * the tonal shaping is kept to what a speech chain needs, as on the LA-2A. The
 * DSP compressor is a feed-forward detector, so the feedback topology and FET
 * non-linearity are not modelled; the ratio, time constants and soft knee carry
 * over. All-button mode (a 12:1..20:1, shifting-timing, distorting mode) has no
 * equivalent here -- it would just be --ratio 20 with a faster attack.
 *
 * "cl1b" is the Tube-Tech CL 1B, the modern optical/tube answer to the LA-2A: a
 * low-distortion non-semiconductor (opto) gain-reduction element after the input
 * transformer, followed by an all-tube push-pull amplifier, so the signal path
 * never touches a semiconductor. Its manual gives real ranges where the LA-2A has
 * none: ratio continuously 2:1..10:1, attack 0.5..300 ms, release 0.05..10 s,
 * threshold +20..-40 dBu, gain off..+30 dB, plus an attack/release select switch
 * with Fixed (1 ms / 50 ms), Manual, and Fix/man (fixed attack, a fast 50 ms
 * release right after a peak, then the manual release time takes over -- a
 * program-dependent slope). The manual's suggested vocal setting is Standard
 * Compression: Compression needed 4-5 dB, Manual, Attack 2 o'clock, Release
 * 10 o'clock, Ratio 10-2 o'clock; the designer calls quick attack/release at
 * ~2:1 his vocal choice. Read against the published ranges, 2 o'clock on the
 * log-tapered attack pot is about 60 ms and 10 o'clock on the release about
 * 2.5 s, with the ratio a little above its 2:1 minimum -- a slow, open attack
 * (consonants pass) and a long, smooth release, the opposite corner from the
 * 1176. Here: ratio 2.5, attack 60 ms, fast release stage 50 ms (the fixed
 * release), tail 2500 ms (the manual release) -- the DSP's two-stage release is
 * the Fix/man slope. The CL 1B has no gate, de-esser or EQ, but this chain is
 * for speech: gate off, light de-ess, the same minimal shaping as the LA-2A.
 * Knee width is not published; 8 dB soft knee sits between the speech preset's
 * 6 dB and the LA-2A's 10 dB. The DSP is a feed-forward detector, so the
 * opto cell and tube stage themselves are not modelled. */
#define SF_PRESETS(X)                                                      \
X("speech", "default: spoken word, videos, lectures",                      \
  85.0f, -2.0f, 2800.0f, 3.5f, 2.0f,  5.0f, -30.0f,                        \
  -22.0f, 3.0f,  8.0f, 120.0f, 0.0f, 6.0f, 6.0f,                           \
  -55.0f, 1.5f, 18.0f, -1.5f)                                              \
X("call", "aggressive: voice calls, conferencing, quiet mic",              \
  110.0f, -2.5f, 3000.0f, 4.0f, 2.5f,  6.0f, -28.0f,                       \
  -24.0f, 4.0f,  5.0f,  90.0f, 0.0f, 8.0f, 6.0f,                           \
  -52.0f, 2.0f, 24.0f, -2.0f)                                              \
X("gentle", "transparent: light touch, keeps natural dynamics",            \
  80.0f, -1.0f, 2600.0f, 2.0f, 1.0f,  3.0f, -32.0f,                        \
  -18.0f, 2.0f, 12.0f, 180.0f, 0.0f, 3.0f, 6.0f,                           \
  -70.0f, 1.2f,  9.0f, -1.0f)                                              \
X("noisy", "noisy room: stronger gate, more compression",                  \
  110.0f, -3.0f, 3000.0f, 4.0f, 2.0f,  6.0f, -26.0f,                       \
  -26.0f, 3.5f,  6.0f, 100.0f, 0.0f, 9.0f, 8.0f,                           \
  -42.0f, 3.0f, 30.0f, -2.0f)                                              \
X("la2a", "LA-2A leveler: 3:1, 10 ms, 60 ms + 1.5 s two-stage release",    \
  85.0f, -1.5f, 3000.0f, 2.5f, 1.5f,  4.0f, -30.0f,                        \
  -26.0f, 3.0f, 10.0f,  60.0f, 1500.0f, 8.0f, 10.0f,                       \
  -90.0f, 1.5f, 18.0f, -1.0f)                                              \
X("1176", "1176LN FET: 4:1, 100 us attack, program-dependent release",     \
  85.0f, -1.5f, 3000.0f, 2.5f, 1.5f,  4.0f, -30.0f,                        \
  -24.0f, 4.0f,  0.1f,  80.0f, 400.0f, 7.0f, 6.0f,                         \
  -90.0f, 1.5f, 18.0f, -1.0f)                                              \
X("cl1b", "CL 1B opto/tube: 2.5:1, 60 ms attack, 2.5 s release",          \
  85.0f, -1.5f, 3000.0f, 2.5f, 1.5f,  4.0f, -30.0f,                        \
  -24.0f, 2.5f, 60.0f,  50.0f, 2500.0f, 6.0f, 8.0f,                        \
  -90.0f, 1.5f, 18.0f, -1.0f)                                              \
/* The user preset: its defaults are the speech values, and the stored file
 * ($XDG_CONFIG_HOME/speechfit/user.preset) overrides whichever fields the user
 * changed. The CLI resolves it on every `--preset user` (see speechfit_user.c),
 * so the emitter, the GUI and the live chain all read the same numbers. */    \
X("user", "your own settings: edit in the window or with --save-user",      \
  85.0f, -2.0f, 2800.0f, 3.5f, 2.0f,  5.0f, -30.0f,                        \
  -22.0f, 3.0f,  8.0f, 120.0f, 0.0f, 6.0f, 6.0f,                           \
  -55.0f, 1.5f, 18.0f, -1.5f)

#endif
