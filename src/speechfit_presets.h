/* speechfit_presets.h - tuned parameter sets, shared by the CLI and the
 * PipeWire config emitter so both always agree.
 *
 * Use as:
 *   #define X(name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max,
 *                 deess_thr, thr, ratio, att, rel, makeup, knee,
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
          comp_makeup_db, comp_knee_db;
    float gate_thresh_db, gate_ratio, gate_floor_db;
    float lim_ceiling_db;
} Preset;

/* shared frequencies used by every preset */
#define SF_MUD_HZ     240.0f
#define SF_CLAR_HZ   5500.0f
#define SF_DEESS_HZ  6500.0f
#define SF_LIM_LOOK     5.0f
#define SF_LIM_REL     30.0f

#define SF_PRESETS(X)                                                      \
X("speech", "default: spoken word, videos, lectures",                      \
  85.0f, -2.0f, 2800.0f, 3.5f, 2.0f,  5.0f, -30.0f,                        \
  -22.0f, 3.0f,  8.0f, 120.0f, 6.0f, 6.0f,                                 \
  -55.0f, 1.5f, 18.0f, -1.5f)                                              \
X("call", "aggressive: voice calls, conferencing, quiet mic",              \
  110.0f, -2.5f, 3000.0f, 4.0f, 2.5f,  6.0f, -28.0f,                       \
  -24.0f, 4.0f,  5.0f,  90.0f, 8.0f, 6.0f,                                 \
  -52.0f, 2.0f, 24.0f, -2.0f)                                              \
X("gentle", "transparent: light touch, keeps natural dynamics",            \
  80.0f, -1.0f, 2600.0f, 2.0f, 1.0f,  3.0f, -32.0f,                        \
  -18.0f, 2.0f, 12.0f, 180.0f, 3.0f, 6.0f,                                 \
  -70.0f, 1.2f,  9.0f, -1.0f)                                              \
X("noisy", "noisy room: stronger gate, more compression",                  \
  110.0f, -3.0f, 3000.0f, 4.0f, 2.0f,  6.0f, -26.0f,                       \
  -26.0f, 3.5f,  6.0f, 100.0f, 9.0f, 8.0f,                                 \
  -42.0f, 3.0f, 30.0f, -2.0f)

#endif
