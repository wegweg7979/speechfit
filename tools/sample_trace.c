/* tools/sample_trace.c - how fast do the detectors actually move?
 *
 * The DSP declares its time constants in milliseconds and turns each into one
 * coefficient with ms_coef(). This tool measures the real thing instead of trusting
 * that, because getting that coefficient backwards is silent: the chain still runs,
 * the levels still look sane, and the compressor's gain ends up following the
 * waveform instead of its envelope -- audible as grit, and measurable as -23 dBc of
 * third harmonic on a pure tone (the README has that measurement).
 *
 *   cc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L tools/sample_trace.c \
 *      src/speechfit_dsp.c -o tools/sample_trace -lm
 *   ./tools/sample_trace            # the `speech` preset, 48 kHz
 *   ./tools/sample_trace -r 96000 -a 0.25
 *
 * Exits non-zero if a measured constant is off by more than half. Nothing here is
 * wired into the plugin: it exists so a number in a comment can be checked.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include "../src/speechfit_dsp.h"
#include "../src/speechfit_presets.h"

#define X(name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, \
          att, rel, rel_tail, makeup, knee, gate_thr, gate_ratio, gate_range, ceil)       \
    { name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, att, \
      rel, rel_tail, makeup, knee, gate_thr, gate_ratio, gate_range, ceil },
static const Preset kPresets[] = { SF_PRESETS(X) };
#undef X

static void use_preset(SfState *s, const Preset *p)
{
    s->hpf_hz = 0.0f; /* off for the probe: the step has to reach the detectors */
    s->mud_hz = SF_MUD_HZ;
    s->mud_db = p->mud_db;
    s->pres_hz = p->pres_hz;
    s->pres_db = p->pres_db;
    s->clar_hz = SF_CLAR_HZ;
    s->clar_db = p->clar_db;
    s->deess_hz = SF_DEESS_HZ;
    s->deess_max_db = p->deess_max_db;
    s->deess_thresh_db = p->deess_thresh_db;
    s->comp_thresh_db = p->comp_thresh_db;
    s->comp_ratio = p->comp_ratio;
    s->comp_attack_ms = p->comp_attack_ms;
    s->comp_release_ms = p->comp_release_ms;
    s->comp_release_tail_ms = p->comp_release_tail_ms;
    s->comp_makeup_db = p->comp_makeup_db;
    s->comp_knee_db = p->comp_knee_db;
    s->gate_thresh_db = p->gate_thresh_db;
    s->gate_ratio = p->gate_ratio;
    s->gate_floor_db = p->gate_floor_db;
    s->lim_ceiling_db = p->lim_ceiling_db;
    s->lim_lookahead_ms = SF_LIM_LOOK;
    s->lim_release_ms = SF_LIM_REL;
    sf_apply(s);
}

static double peek_gate(const SfState *s) { return (double)s->env_gate; }
static double peek_comp(const SfState *s) { return (double)s->env_comp; }

/* Samples until the envelope first reaches 63 % of the level it settles at, for a
 * level step from silence: the definition of the time constant the code declares.
 *
 * The probe is a *step*, not a tone. A tone's |x| ripples at twice its frequency,
 * so chasing 63 % of the rippled crest reads about twice the declared constant for
 * a perfectly good filter; a step gives the detector one constant target. That in
 * turn needs the high-pass out of the way (see use_preset above), or the step is
 * filtered off before it reaches the compressor's detector and the envelope spends
 * the run chasing a target of about zero. */
static int rise_samples(SfState *s, double value, int n, double (*peek)(const SfState *))
{
    double *env = (double *)malloc(sizeof(double) * (size_t)n);
    if (!env)
        return n;
    double settled = 0.0;
    for (int i = 0; i < n; i++) {
        float frame[2] = {(float)value, (float)value};
        sf_process(s, frame, 1);
        env[i] = peek(s);
        if (env[i] > settled)
            settled = env[i];
    }
    const double target = 0.632 * settled;
    int rise = n;
    for (int i = 0; i < n; i++) {
        if (env[i] >= target) {
            rise = i + 1;
            break;
        }
    }
    free(env);
    return rise;
}

/* Is the measured rise within 50 % of what the code declares? The point of this
 * tool is the 48x class of mistake, so it is not a precision instrument. */
static int plausible(int samples, double declared_ms, int rate)
{
    const double got_ms = samples * 1000.0 / rate;
    return got_ms >= declared_ms * 0.5 && got_ms <= declared_ms * 1.5;
}

/* Drive `value` through the state until the envelope has settled, and report the
 * level it settled at: the starting point a release measurement needs. */
static double settle_env(SfState *s, double value, int n)
{
    double peak = 0.0;
    for (int i = 0; i < n; i++) {
        float frame[2] = {(float)value, (float)value};
        sf_process(s, frame, 1);
        if (s->env_comp > peak)
            peak = (double)s->env_comp;
    }
    return peak;
}

/* Samples until the compressor envelope has fallen to `frac` of `from`, with the
 * input now silent. This is the release, measured: the fast stage should give up
 * half in about 0.69 x the declared release, and a two-stage tail should make the
 * last stretch much slower than the first. */
static int fall_samples(SfState *s, double from, double frac, int n)
{
    const double target = from * frac;
    for (int i = 0; i < n; i++) {
        float frame[2] = {0.0f, 0.0f};
        sf_process(s, frame, 1);
        if ((double)s->env_comp <= target)
            return i + 1;
    }
    return n;
}

int main(int argc, char **argv)
{
    int rate = 48000, samples = 20000;
    double amp = 0.5;
    const char *preset_name = "speech";
    for (int i = 1; i < argc; i++) {
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(argv[i], "-r") && v) { rate = atoi(v); i++; }
        else if (!strcmp(argv[i], "-n") && v) { samples = atoi(v); i++; }
        else if (!strcmp(argv[i], "-a") && v) { amp = atof(v); i++; }
        else if (!strcmp(argv[i], "-p") && v) { preset_name = v; i++; }
        else { fprintf(stderr, "usage: sample_trace [-p preset] [-r rate] [-n samples] [-a amp]\n"); return 2; }
    }

    const Preset *p = &kPresets[0]; /* speech */
    for (size_t i = 0; i < sizeof(kPresets) / sizeof(kPresets[0]); i++)
        if (!strcmp(kPresets[i].name, preset_name))
            p = &kPresets[i];
    SfState s;
    memset(&s, 0, sizeof(s));
    if (sf_init(&s, rate, 2) != 0)
        return 1;
    use_preset(&s, p);

    /* env_gate tracks the input's peak, env_comp tracks its square. */
    const int gate = rise_samples(&s, amp, samples, peek_gate);
    memset(&s, 0, sizeof(s));
    sf_init(&s, rate, 2);
    use_preset(&s, p);
    const int comp = rise_samples(&s, amp, samples, peek_comp);

    const double per_ms = rate / 1000.0;
    printf("preset %s at %d Hz\n", p->name, rate);
    printf("gate  envelope: reaches 63%% after %5d samples (%8.4f ms)   declared  1 ms attack%s\n",
           gate, gate / per_ms, plausible(gate, 1.0, rate) ? "" : "   <-- WRONG");
    printf("comp  envelope: reaches 63%% after %5d samples (%8.4f ms)   declared %2.0f ms attack%s\n",
           comp, comp / per_ms, (double)p->comp_attack_ms,
           plausible(comp, p->comp_attack_ms, rate) ? "" : "   <-- WRONG");
    printf("\nA one-pole over `t` samples takes `1 - exp(-1/t)` of its step per sample.\n"
           "ms_coef() returning `exp(-1/t)` (the fraction that *survives*) made the\n"
           "callers `env += (target - env) * coef` move ~98%% of the way in one sample,\n"
           "so every declared time constant ran about %.0fx fast: the compressor's gain\n"
           "then followed the waveform itself and modulated a 1 kHz tone at 1 kHz\n"
           "(-23 dBc of third harmonic on everything). It now returns the step taken.\n",
           per_ms);

    /* ---- release, measured: the second half of a two-stage release ---- */
    memset(&s, 0, sizeof(s));
    sf_init(&s, rate, 2);
    use_preset(&s, p);
    const double settled = settle_env(&s, amp, samples);
    const int half = fall_samples(&s, settled, 0.5, samples * 20);
    const int deep = fall_samples(&s, settled, 0.01, samples * 20);
    const double half_ms = half * 1000.0 / rate;
    const double deep_ms = deep * 1000.0 / rate;
    const double ratio = half_ms > 0.0 ? deep_ms / half_ms : 0.0;

    printf("comp  release  : half out after %6.2f ms, 20 dB down after %8.2f ms (%.1fx)\n",
           half_ms, deep_ms, ratio);
    printf("                 declared %.0f ms%s\n", (double)p->comp_release_ms,
           p->comp_release_tail_ms > 1.0f ? " then a two-stage tail" : "");
    if (p->comp_release_tail_ms > 1.0f) {
        printf("                 tail %.0f ms after the first half of the reduction: the\n"
               "                 last stretch is %.1fx the time the first half takes%s\n",
               (double)p->comp_release_tail_ms, ratio,
               ratio > 10.0 ? "" : "   <-- no two-stage release!");
    }

    /* A single pole recovers 20 dB in ln(100) x its constant, which is ~6.6x the
     * time it takes to give up half; a two-stage release is an order of magnitude
     * slower at the end than at the start. That gap is the measurement. */
    const int ok = plausible(gate, 1.0, rate) && plausible(comp, p->comp_attack_ms, rate)
                   && (!(p->comp_release_tail_ms > 1.0f) || ratio > 10.0);
    sf_free(&s);
    return ok ? 0 : 1;
}
