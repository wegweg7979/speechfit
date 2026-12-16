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
#define SF_LIM_REL     30.0f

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
 * to what a leveler needs. Use --ratio 10 to sit in its Limit mode. */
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
/* The user preset: its defaults are the speech values, and the stored file
 * ($XDG_CONFIG_HOME/speechfit/user.preset) overrides whichever fields the user
 * changed. The CLI resolves it on every `--preset user` (see speechfit_user.c),
 * so the emitter, the GUI and the live chain all read the same numbers. */    \
X("user", "your own settings: edit in the window or with --save-user",      \
  85.0f, -2.0f, 2800.0f, 3.5f, 2.0f,  5.0f, -30.0f,                        \
  -22.0f, 3.0f,  8.0f, 120.0f, 0.0f, 6.0f, 6.0f,                           \
  -55.0f, 1.5f, 18.0f, -1.5f)

#endif
