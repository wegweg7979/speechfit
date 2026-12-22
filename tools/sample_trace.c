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
/* The compressor's smoothed gain reduction (dB, <= 0): since the ballistics
 * moved into the gain domain this, not the detector envelope, is the
 * quantity the declared attack/release times. Measuring env_comp here (as
 * this tool used to) would report the detector's fixed smoothing, which is
 * deliberately a fraction of the declared times. */
static double peek_comp_gr(const SfState *s) { return (double)s->comp_gr_db; }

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

/* Samples until the compressor's gain reduction first reaches 63 % of the
 * level it settles at, for a level step from silence: the end-to-end attack,
 * detector lag included. settled is negative; the target is 63 % of it. */
static int rise_samples_gr(SfState *s, double value, int n)
{
    double *gr = (double *)malloc(sizeof(double) * (size_t)n);
    if (!gr)
        return n;
    double settled = 0.0;
    for (int i = 0; i < n; i++) {
        float frame[2] = {(float)value, (float)value};
        sf_process(s, frame, 1);
        gr[i] = peek_comp_gr(s);
        if (gr[i] < settled)
            settled = gr[i];
    }
    const double target = 0.632 * settled;
    int rise = n;
    for (int i = 0; i < n; i++) {
        if (gr[i] <= target) {
            rise = i + 1;
            break;
        }
    }
    free(gr);
    return rise;
}

/* Drive `value` through the state until the gain reduction has settled, and
 * report it (negative dB): the starting point a release measurement needs. */
static double settle_gr(SfState *s, double value, int n)
{
    double settled = 0.0;
    for (int i = 0; i < n; i++) {
        float frame[2] = {(float)value, (float)value};
        sf_process(s, frame, 1);
        if (peek_comp_gr(s) < settled)
            settled = peek_comp_gr(s);
    }
    return settled;
}

/* With the input now silent, how long until the gain reduction is back to
 * half its settled magnitude (half_out), and until it is within 0.5 dB of
 * fully recovered (deep_out)? The second number is an absolute remainder,
 * not a fraction of the first, so it stays comparable across presets whose
 * settled reduction differs. */
static void fall_samples_gr(SfState *s, double settled, int n, int *half_out, int *deep_out)
{
    *half_out = n;
    *deep_out = n;
    const double half = 0.5 * fabs(settled);
    for (int i = 0; i < n; i++) {
        float frame[2] = {0.0f, 0.0f};
        sf_process(s, frame, 1);
        const double mag = fabs(peek_comp_gr(s));
        if (*half_out == n && mag <= half)
            *half_out = i + 1;
        if (mag <= 0.5) {
            *deep_out = i + 1;
            break;
        }
    }
}

/* The limiter, probed with what it exists for: one isolated hot sample in an
 * otherwise steady tone. Two things must hold that a level test alone cannot
 * see. (1) The peak comes out under the ceiling -- with the window expiring
 * one sample too early (the old code) an isolated peak never limited itself
 * and only the hard clamp saved the ceiling. (2) The gain must not step in
 * one sample: the largest sample-to-sample jump outside the impulse's own
 * emergence (where the input itself jumps) stays at the tone's natural slope
 * (~0.005). A one-sample gain snap -- the old instant attack -- puts a step
 * of roughly tone_amp x gain_delta (here ~0.03) into the audio one look-ahead
 * before the peak. The impulse is placed at a sine peak, and one look-ahead
 * at 200 Hz is exactly one period, so the snap would land on a peak too. */
static int limiter_check(int rate)
{
    SfState s;
    memset(&s, 0, sizeof(s));
    if (sf_init(&s, rate, 2) != 0)
        return 0;
    s.hpf_hz = 0.0f;
    s.mud_db = 0.0f;
    s.pres_db = 0.0f;
    s.clar_db = 0.0f;
    s.deess_max_db = 0.0f;
    s.comp_thresh_db = 0.0f;
    s.comp_ratio = 1.0f;
    s.comp_attack_ms = 1.0f;
    s.comp_release_ms = 100.0f;
    s.comp_makeup_db = 0.0f;
    s.comp_knee_db = 0.1f;
    s.gate_thresh_db = -90.0f;
    s.lim_ceiling_db = -1.5f;
    s.lim_lookahead_ms = SF_LIM_LOOK;
    s.lim_release_ms = SF_LIM_REL;
    sf_apply(&s);

    const int total = rate;          /* one second */
    const int imp = 12060;           /* a 200 Hz peak: period 240, 12060 % 240 == 60 */
    const int delay = s.delay_frames;
    float *out = (float *)malloc(sizeof(float) * (size_t)total * 2);
    if (!out) { sf_free(&s); return 0; }
    for (int i = 0; i < total; i++) {
        float v = (i == imp) ? 0.99f
                             : (float)(0.2 * sin(2.0 * M_PI * 200.0 * (double)i / (double)rate));
        float frame[2] = {v, v};
        sf_process(&s, frame, 1);
        out[(size_t)i * 2] = frame[0];
        out[(size_t)i * 2 + 1] = frame[1];
    }

    float pk = 0.0f;
    for (int i = 0; i < total * 2; i++)
        if (fabsf(out[i]) > pk) pk = fabsf(out[i]);
    float maxstep = 0.0f;
    for (int i = 2000; i < total; i++) {
        if (i >= imp + delay - 2 && i <= imp + delay + 2)
            continue; /* the impulse itself legitimately jumps there */
        const float step = fabsf(out[(size_t)i * 2] - out[(size_t)(i - 1) * 2]);
        if (step > maxstep) maxstep = step;
    }
    const double pk_db = 20.0 * log10((double)pk > 1e-12 ? (double)pk : 1e-12);
    const int ok = pk_db <= (double)s.lim_ceiling_db + 0.05 && maxstep < 0.02f;
    printf("limiter impulse: peak out %6.2f dBFS (ceiling %.1f), max step outside the impulse %.4f (limit 0.02)%s\n",
           pk_db, (double)s.lim_ceiling_db, (double)maxstep, ok ? "" : "   <-- WRONG");
    free(out);
    sf_free(&s);
    return ok;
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

    /* env_gate tracks the input's peak. The compressor is measured on its
     * gain reduction, the quantity in use_proc() whose attack is declared. */
    const int gate = rise_samples(&s, amp, samples, peek_gate);
    memset(&s, 0, sizeof(s));
    sf_init(&s, rate, 2);
    use_preset(&s, p);
    const int comp = rise_samples_gr(&s, amp, samples);

    const double per_ms = rate / 1000.0;
    printf("preset %s at %d Hz\n", p->name, rate);
    printf("gate  envelope: reaches 63%% after %5d samples (%8.4f ms)   declared  1 ms attack%s\n",
           gate, gate / per_ms, plausible(gate, 1.0, rate) ? "" : "   <-- WRONG");
    printf("comp  reduction: reaches 63%% after %5d samples (%8.4f ms)   declared %2g ms attack%s\n",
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
    const double settled = settle_gr(&s, amp, samples);
    int half = 0, deep = 0;
    fall_samples_gr(&s, settled, samples * 40, &half, &deep);
    const double half_ms = half * 1000.0 / rate;
    const double deep_ms = deep * 1000.0 / rate;
    const double ratio = half_ms > 0.0 ? deep_ms / half_ms : 0.0;

    printf("comp  release  : half out after %6.2f ms, within 0.5 dB of rest after %8.2f ms (%.1fx)\n",
           half_ms, deep_ms, ratio);
    printf("                 declared %.0f ms%s\n", (double)p->comp_release_ms,
           p->comp_release_tail_ms > 1.0f ? " then a two-stage tail" : "");
    if (p->comp_release_tail_ms > 1.0f) {
        printf("                 tail %.0f ms after the first half of the reduction: the\n"
               "                 last stretch is %.1fx the time the first half takes%s\n",
               (double)p->comp_release_tail_ms, ratio,
               ratio > 10.0 ? "" : "   <-- no two-stage release!");
    }

    /* A single pole gives back the last stretch in a few times the time it
     * takes to give up half; a two-stage release is an order of magnitude
     * slower at the end than at the start. That gap is the measurement. */
    const int lim_ok = limiter_check(rate);
    const int ok = plausible(gate, 1.0, rate) && plausible(comp, p->comp_attack_ms, rate)
                   && (!(p->comp_release_tail_ms > 1.0f) || ratio > 10.0)
                   && lim_ok;
    sf_free(&s);
    return ok ? 0 : 1;
}
