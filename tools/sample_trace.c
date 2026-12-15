/* tools/sample_trace.c - how fast do the detectors actually move?
 *
 * The DSP declares its time constants in milliseconds and derives one coefficient
 * per stage with ms_coef(). This tool measures the real thing instead of trusting
 * that: it steps the input from silence to a steady level and counts the samples
 * each envelope needs to reach 63 % of it, which is the definition of the time
 * constant it claims.
 *
 *   cc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L tools/sample_trace.c \
 *      src/speechfit_dsp.c -o tools/sample_trace -lm
 *   ./tools/sample_trace            # the `speech` preset, 48 kHz
 *   ./tools/sample_trace -n 4000 -a 0.25
 *
 * Nothing here is wired into the plugin: it exists so a number in a comment can
 * be checked.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/speechfit_dsp.h"
#include "../src/speechfit_presets.h"

#define X(name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, \
          att, rel, makeup, knee, gate_thr, gate_ratio, gate_range, ceil)                 \
    { name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, att, \
      rel, makeup, knee, gate_thr, gate_ratio, gate_range, ceil },
static const Preset kPresets[] = { SF_PRESETS(X) };
#undef X

static void use_preset(SfState *s, const Preset *p)
{
    s->hpf_hz = p->hpf_hz;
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

/* Samples until the envelope first reaches 63 % of its target: the definition of
 * the time constant the comment declares. */
static double peek_gate(const SfState *s) { return (double)s->env_gate; }
static double peek_comp(const SfState *s) { return (double)s->env_comp; }

static int rise_samples(SfState *s, double amp, int n, double target,
                        double (*peek)(const SfState *))
{
    for (int i = 1; i <= n; i++) {
        float frame[2] = {(float)amp, (float)amp};
        sf_process(s, frame, 1);
        if (peek(s) >= 0.632 * target) return i;
    }
    return n;
}

int main(int argc, char **argv)
{
    int rate = 48000, samples = 20000;
    double amp = 0.5;
    for (int i = 1; i < argc; i++) {
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(argv[i], "-r") && v) { rate = atoi(v); i++; }
        else if (!strcmp(argv[i], "-n") && v) { samples = atoi(v); i++; }
        else if (!strcmp(argv[i], "-a") && v) { amp = atof(v); i++; }
        else { fprintf(stderr, "usage: sample_trace [-r rate] [-n samples] [-a amp]\n"); return 2; }
    }

    const Preset *p = &kPresets[0]; /* speech */
    SfState s;
    memset(&s, 0, sizeof(s));
    if (sf_init(&s, rate, 2) != 0) return 1;
    use_preset(&s, p);

    /* env_gate tracks the input's peak; env_comp tracks its square. */
    const int gate = rise_samples(&s, amp, samples, amp, peek_gate);
    memset(&s, 0, sizeof(s));
    sf_init(&s, rate, 2);
    use_preset(&s, p);
    const int comp = rise_samples(&s, amp, samples, amp * amp, peek_comp);

    const double per_ms = rate / 1000.0;
    printf("preset %s at %d Hz\n", p->name, rate);
    printf("gate  envelope: 63%% after %5d samples (%8.4f ms)   declared  1 ms attack\n",
           gate, gate / per_ms);
    printf("comp  envelope: 63%% after %5d samples (%8.4f ms)   declared %2.0f ms attack\n",
           comp, comp / per_ms, (double)p->comp_attack_ms);
    printf("\nms_coef() returns exp(-1/t): the fraction that SURVIVES one sample.\n"
           "Used as `env += (target - env) * coef` it acts as a rate instead, so the\n"
           "envelopes reach their target in ~1 sample: every time constant in the\n"
           "chain is about %.0fx faster than it is declared to be at this rate.\n",
           per_ms);
    sf_free(&s);
    return 0;
}
