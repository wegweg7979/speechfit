/* speechfit_dsp.c - speech-optimised compressor / limiter DSP core
 *
 * Chain:  gate/expander -> 4th-order HPF -> mud cut -> presence lift
 *         -> consonant lift -> dynamic de-esser -> compressor
 *         -> look-ahead brickwall limiter
 *
 * Design goals: intelligibility of speech (presence region 2-4 kHz),
 * controlled dynamic range, no clipping, low latency (5 ms limiter
 * look-ahead only), stable at any sample rate.
 *
 * The dynamics are decoupled in the textbook way (level detector ->
 * static gain computer -> gain smoothing), because that is what makes the
 * numbers on the knobs true:
 *
 *   - The compressor has a fast, fixed smoothing detector (a branching
 *     mean-square envelope whose attack/release are a fraction of the
 *     declared ballistics, so it tracks the programme without rippling at
 *     audio rate) and then attack/release smoothing applied to the gain
 *     reduction itself, in dB. The declared attack is therefore the time
 *     the reduction takes to reach 63 % of its target, at any level, ratio
 *     or knee -- which the previous design (ballistics on the squared
 *     detector, before the curve) could not promise: its amplitude attack
 *     ran at about half the declared time and its release stretched with
 *     the amount of overshoot above threshold.
 *   - The same holds for the expander, whose gain is smoothed in dB and
 *     which holds open for 90 ms after the detector was last above
 *     threshold, so word tails are not chopped.
 *   - The de-esser is a parallel mix, not a redesigned shelf: the signal
 *     is crossfaded toward a statically designed max-cut shelf by a scalar
 *     that follows the sibilance envelope. No coefficient ever changes
 *     while audio runs, so there is no per-block step to zipper.
 *   - The limiter's sliding-window maximum includes the sample the gain
 *     is about to be applied to (it expired one sample too early before,
 *     so an isolated peak escaped its own gain and was caught only by the
 *     hard clamp), its attack is smoothed over the look-ahead instead of
 *     snapping in one sample, and the final safety clip is soft.
 *
 * All per-sample maths is float expf/log10f; coefficients are cached by
 * sf_apply() instead of being recomputed with exp() on every block, flat
 * EQ stages are skipped, and the limiter ring is a power of two indexed
 * by mask rather than by per-sample integer division.
 */
#include "speechfit_dsp.h"

#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ln(10)/20: multiply a dB value by this to feed expf(). */
#define SF_DB2LN 0.11512925464970229f

enum { BQ_LPF = 0, BQ_HPF, BQ_PEAK, BQ_HSHELF, BQ_LSHELF, BQ_BPF };

double sf_db_to_lin(double db) { return pow(10.0, db / 20.0); }
double sf_lin_to_db(double lin) { return 20.0 * log10(lin > 1e-12 ? lin : 1e-12); }

static inline float sf_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float lin_to_db_f(float x)
{
    return 20.0f * log10f(x > 1e-12f ? x : 1e-12f);
}

static inline float ms_to_db_f(float ms)
{
    return 10.0f * log10f(ms > 1e-24f ? ms : 1e-24f);
}

static inline float db_to_lin_f(float db)
{
    return expf(db * SF_DB2LN);
}

/* ---------- biquad design (RBJ cookbook) ---------- */
static void bq_design(SfBqC *c, int type, double fs, double f0, double q, double gain_db)
{
    if (!(f0 >= 5.0)) f0 = 5.0; /* also catches NaN */
    if (f0 > fs * 0.45) f0 = fs * 0.45;
    if (!(q >= 0.05)) q = 0.05;

    const double w0 = 2.0 * M_PI * f0 / fs;
    const double cw = cos(w0), sw = sin(w0);
    const double alpha = sw / (2.0 * q);
    const double A = pow(10.0, gain_db / 40.0);

    double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

    switch (type) {
    case BQ_LPF:
        b0 = (1 - cw) * 0.5; b1 = 1 - cw; b2 = (1 - cw) * 0.5;
        a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        break;
    case BQ_HPF:
        b0 = (1 + cw) * 0.5; b1 = -(1 + cw); b2 = (1 + cw) * 0.5;
        a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        break;
    case BQ_PEAK:
        b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
        a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
        break;
    case BQ_BPF: /* constant 0 dB peak gain */
        b0 = alpha; b1 = 0; b2 = -alpha;
        a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        break;
    case BQ_HSHELF: {
        const double sA = sqrt(A);
        b0 = A * ((A + 1) + (A - 1) * cw + 2 * sA * alpha);
        b1 = -2 * A * ((A - 1) + (A + 1) * cw);
        b2 = A * ((A + 1) + (A - 1) * cw - 2 * sA * alpha);
        a0 = (A + 1) - (A - 1) * cw + 2 * sA * alpha;
        a1 = 2 * ((A - 1) - (A + 1) * cw);
        a2 = (A + 1) - (A - 1) * cw - 2 * sA * alpha;
        break;
    }
    case BQ_LSHELF: {
        const double sA = sqrt(A);
        b0 = A * ((A + 1) - (A - 1) * cw + 2 * sA * alpha);
        b1 = 2 * A * ((A - 1) - (A + 1) * cw);
        b2 = A * ((A + 1) - (A - 1) * cw - 2 * sA * alpha);
        a0 = (A + 1) + (A - 1) * cw + 2 * sA * alpha;
        a1 = -2 * ((A - 1) + (A + 1) * cw);
        a2 = (A + 1) + (A - 1) * cw - 2 * sA * alpha;
        break;
    }
    }

    c->b0 = (float)(b0 / a0);
    c->b1 = (float)(b1 / a0);
    c->b2 = (float)(b2 / a0);
    c->a1 = (float)(a1 / a0);
    c->a2 = (float)(a2 / a0);
}

static inline float bq_run(const SfBqC *c, SfBqS *s, float x, int ch)
{
    const float y = c->b0 * x + s->z1[ch];
    s->z1[ch] = c->b1 * x - c->a1 * y + s->z2[ch];
    s->z2[ch] = c->b2 * x - c->a2 * y;
    return y;
}

/* Flush denormal-ish filter state. 1e-18 is about -360 dBFS in a state that
 * carries signal amplitude, so this is inaudible by a very wide margin, and
 * the branch is almost always false (predictable). Every biquad gets it now,
 * not three of seven, z2 as well as z1. */
static inline void flush_bq(SfBqS *s, int ch)
{
    for (int c = 0; c < ch; c++) {
        if (fabsf(s->z1[c]) < 1e-18f) s->z1[c] = 0.0f;
        if (fabsf(s->z2[c]) < 1e-18f) s->z2[c] = 0.0f;
    }
}

/* Per-sample weight for a one-pole with time constant `ms`.
 *
 * It must be the fraction of the step that is *taken* each sample: the callers do
 * `env += (target - env) * ms_coef(...)`. Returning the retention
 * (`exp(-1/t)`, i.e. ~0.98 for a 1 ms constant at 48 kHz) made every envelope
 * jump 98 % of the way in one sample, so all of the declared time constants ran
 * about 48x fast -- the compressor's gain then followed the waveform itself and
 * modulated a 1 kHz tone at 1 kHz, which is the -23 dBc third harmonic this used
 * to put on everything (see tools/sample_trace). */
static inline double ms_coef(double ms, int fs)
{
    double t = ms * 0.001 * (double)fs;
    if (t < 1.0) t = 1.0;
    return 1.0 - exp(-1.0 / t);
}

/* Smallest power of two >= n (n >= 1). */
static int pow2_at_least(int n)
{
    int cap = 1;
    while (cap < n) cap <<= 1;
    return cap;
}

/* ---------- life cycle ---------- */
int sf_init(SfState *s, int fs, int ch)
{
    if (!s || ch < 1 || ch > SF_MAXCH || fs < 8000) return -1;
    memset(s, 0, sizeof(*s));
    s->fs = fs;
    s->ch = ch;

    int la = (int)lround(5.0 * 0.001 * fs);
    if (la < 8) la = 8;
    s->delay_frames = la;
    s->delay = (float *)calloc((size_t)la * ch, sizeof(float));
    s->dq_cap = pow2_at_least(la + 2);
    s->dq_mask = s->dq_cap - 1;
    s->dq_val = (float *)calloc((size_t)s->dq_cap, sizeof(float));
    s->dq_idx = (long *)calloc((size_t)s->dq_cap, sizeof(long));
    if (!s->delay || !s->dq_val || !s->dq_idx) { sf_free(s); return -1; }

    s->gate_gain = 1.0f;
    s->lim_gain = 1.0f;
    s->lim_lookahead_ms = 5.0f;
    s->lim_release_ms = 50.0f;
    s->inited = 1;
    return 0;
}

void sf_free(SfState *s)
{
    if (!s) return;
    free(s->delay);      s->delay = NULL;
    free(s->dq_val);     s->dq_val = NULL;
    free(s->dq_idx);     s->dq_idx = NULL;
    s->delay_frames = 0;
    s->dq_cap = s->dq_mask = 0;
    s->coeffs_valid = 0;
}

/* A parameter a host left at NaN (or Inf) must not poison the filter states
 * for the life of the instance: reset that one field to a sane default. The
 * LADSPA wrapper already clamps live values; this is the seat belt for the
 * control-port path and for direct DSP users. */
static void sanitize_params(SfState *s)
{
#define SAN(field, dflt) do { if (!isfinite(s->field)) s->field = (dflt); } while (0)
    SAN(hpf_hz, 0.0f);
    SAN(mud_hz, 240.0f);   SAN(mud_db, 0.0f);
    SAN(pres_hz, 2800.0f); SAN(pres_db, 0.0f);
    SAN(clar_hz, 5500.0f); SAN(clar_db, 0.0f);
    SAN(deess_hz, 6500.0f); SAN(deess_max_db, 0.0f); SAN(deess_thresh_db, -30.0f);
    SAN(comp_thresh_db, -22.0f); SAN(comp_ratio, 3.0f);
    SAN(comp_attack_ms, 8.0f);   SAN(comp_release_ms, 120.0f);
    SAN(comp_release_tail_ms, 0.0f);
    SAN(comp_makeup_db, 0.0f);   SAN(comp_knee_db, 6.0f);
    SAN(gate_thresh_db, -90.0f); SAN(gate_ratio, 1.5f); SAN(gate_floor_db, 18.0f);
    SAN(lim_ceiling_db, -1.5f);  SAN(lim_lookahead_ms, 5.0f); SAN(lim_release_ms, 50.0f);
#undef SAN
}

void sf_apply(SfState *s)
{
    if (!s || !s->inited) return;
    sanitize_params(s);
    const int fs = s->fs;
    const double fsd = (double)fs;

    /* Limiter look-ahead: sf_init sized the delay at 5 ms because at that
     * point the caller's lim_lookahead_ms was not known yet. Honour the
     * parameter here (it was previously stored and never read). Resizing
     * resets the limiter's delay line and gain -- a parameter change, not a
     * per-sample event -- and keeping the old delay on allocation failure
     * is better than corrupting a running chain. */
    {
        int want = s->lim_lookahead_ms > 0.1f
                       ? (int)lround((double)s->lim_lookahead_ms * 0.001 * fsd)
                       : (int)lround(5.0 * 0.001 * fsd);
        if (want < 8) want = 8;
        if (want > fs) want = fs; /* a look-ahead past 1 s is a bug, not a setting */
        if (want != s->delay_frames) {
            const int cap = pow2_at_least(want + 2);
            float *nd = (float *)calloc((size_t)want * s->ch, sizeof(float));
            float *nv = (float *)calloc((size_t)cap, sizeof(float));
            long  *ni = (long *)calloc((size_t)cap, sizeof(long));
            if (nd && nv && ni) {
                free(s->delay); free(s->dq_val); free(s->dq_idx);
                s->delay = nd; s->dq_val = nv; s->dq_idx = ni;
                s->delay_frames = want;
                s->dq_cap = cap; s->dq_mask = cap - 1;
                s->delay_pos = s->dq_head = s->dq_len = 0;
                s->t = 0;
                s->lim_gr_db = 0.0f;
                s->lim_gain = 1.0f;
            } else {
                free(nd); free(nv); free(ni);
            }
        }
    }

    /* Stage enables: a flat biquad still costs five multiplies per sample
     * per channel to multiply by one and add zero. */
    s->hpf_on   = s->hpf_hz > 1.0f;
    s->mud_on   = fabsf(s->mud_db) > 0.01f;
    s->pres_on  = fabsf(s->pres_db) > 0.01f;
    s->clar_on  = fabsf(s->clar_db) > 0.01f;
    s->gate_on  = s->gate_thresh_db > -89.0f;
    s->deess_on = s->deess_max_db > 0.01f;
    s->tail_on  = s->comp_release_tail_ms > 1.0f;

    if (s->hpf_on) {
        /* 4th-order Butterworth as two cascaded biquads */
        bq_design(&s->c_hpf1, BQ_HPF, fsd, s->hpf_hz, 0.54119610, 0.0);
        bq_design(&s->c_hpf2, BQ_HPF, fsd, s->hpf_hz, 1.30656296, 0.0);
    } else {
        bq_design(&s->c_hpf1, BQ_PEAK, fsd, 1000.0, 0.5, 0.0); /* flat */
        bq_design(&s->c_hpf2, BQ_PEAK, fsd, 1000.0, 0.5, 0.0);
    }
    /* EQ gains clamped for the design only: a host port at 1e30 dB would
     * otherwise design Inf coefficients and poison every filter state with
     * NaNs for the life of the instance. ±36 dB is past anything a preset or
     * a control hint can ask for. */
    bq_design(&s->c_mud,   BQ_PEAK, fsd, s->mud_hz,  0.80,
              (double)sf_clampf(s->mud_db, -36.0f, 36.0f));
    bq_design(&s->c_pres,  BQ_PEAK, fsd, s->pres_hz, 1.00,
              (double)sf_clampf(s->pres_db, -36.0f, 36.0f));
    bq_design(&s->c_clar,  BQ_PEAK, fsd, s->clar_hz, 1.20,
              (double)sf_clampf(s->clar_db, -36.0f, 36.0f));
    bq_design(&s->c_bp,    BQ_BPF,  fsd, s->deess_hz, 0.90, 0.0);
    /* The de-esser shelf is now designed ONCE, for the maximum cut (the same
     * clamped maximum the mix math uses). The per-sample reduction
     * crossfades between the dry signal and this shelf's output (see
     * sf_process), so no coefficient ever moves while audio is running. */
    bq_design(&s->c_hs,    BQ_HSHELF, fsd, s->deess_hz, 0.707,
              -(double)sf_clampf(s->deess_max_db, 0.0f, 24.0f));

    /* ---- cached ballistics ---- */
    const float att_ms = sf_clampf(s->comp_attack_ms, 0.01f, 10000.0f);
    const float rel_ms = sf_clampf(s->comp_release_ms, 0.1f, 20000.0f);
    const float ratio  = sf_clampf(s->comp_ratio, 1.0f, 100.0f);

    s->k_gate_att    = (float)ms_coef(1.0, fs);
    s->k_gate_rel    = (float)ms_coef(150.0, fs);
    s->k_gate_att_g  = (float)ms_coef(4.0, fs);   /* closing  */
    /* Opening in the dB domain at the old linear 60 ms tau would take over
     * 100 ms to get within 3 dB of unity from the floor and eat consonant
     * onsets; 20 ms in dB tracks the old linear trajectory's useful part
     * while staying click-free. */
    s->k_gate_rel_g  = (float)ms_coef(20.0, fs);  /* opening  */
    s->gate_hold_samples = (int)lround(90.0 * 0.001 * fsd);

    /* Detector smoothing: a fraction of the declared ballistics. Fast
     * enough that the declared attack/release (in the gain) dominate, slow
     * enough that the detector does not chase the waveform -- and for the
     * slow-attack optical presets (CL 1B: detector attack 12 ms) it keeps
     * their programme-averaging character instead of turning them into
     * peak detectors, which a 1 ms cap did (measured: 1 dB more reduction
     * on steady tones than the detector it replaced). Measured end-to-end
     * by tools/sample_trace. */
    s->k_det_att = (float)ms_coef(sf_clampf(att_ms * 0.20f, 0.02f, 12.0f), fs);
    s->k_det_rel = (float)ms_coef(sf_clampf(rel_ms * 0.15f, 8.0f, 30.0f), fs);
    s->k_comp_att = (float)ms_coef(att_ms, fs);
    s->k_comp_rel = (float)ms_coef(rel_ms, fs);
    s->k_comp_rel_slow = s->tail_on
                             ? (float)ms_coef(sf_clampf(s->comp_release_tail_ms, 1.0f, 20000.0f), fs)
                             : s->k_comp_rel;

    s->k_deess_env_att = (float)ms_coef(1.5, fs);
    s->k_deess_env_rel = (float)ms_coef(60.0, fs);
    s->k_deess_red_att = (float)ms_coef(1.0, fs);
    s->k_deess_red_rel = (float)ms_coef(20.0, fs);

    /* Limiter attack: fast enough that the gain has essentially reached its
     * target by the time the offending peak leaves the look-ahead delay
     * (tau = look-ahead/5.5), slow enough that the gain does not step in
     * one sample and click. */
    const float look_ms = s->lim_lookahead_ms > 0.1f ? s->lim_lookahead_ms : 5.0f;
    s->k_lim_att = (float)ms_coef(sf_clampf(look_ms * 0.18f, 0.25f, 2.0f), fs);
    s->k_lim_rel = (float)ms_coef(sf_clampf(s->lim_release_ms, 1.0f, 10000.0f), fs);

    s->k_comp_thr = s->comp_thresh_db;
    s->k_comp_knee = sf_clampf(s->comp_knee_db, 0.1f, 60.0f);
    s->k_inv_ratio_m1 = (1.0f / ratio) - 1.0f;
    s->k_makeup_db = sf_clampf(s->comp_makeup_db, -60.0f, 60.0f);

    s->k_gate_thr_db = s->gate_thresh_db;
    s->k_gate_ratio_m1 = (s->gate_ratio > 1.0f ? s->gate_ratio : 1.0f) - 1.0f;
    s->k_gate_floor_db = -sf_clampf(s->gate_floor_db, 0.0f, 120.0f);

    s->k_gate_thr_lin = db_to_lin_f(sf_clampf(s->gate_thresh_db, -120.0f, 24.0f));
    s->k_lim_ceil_lin = db_to_lin_f(sf_clampf(s->lim_ceiling_db, -60.0f, 12.0f));
    s->k_deess_max_db = sf_clampf(s->deess_max_db, 0.0f, 24.0f);
    s->k_deess_thr_db = s->deess_thresh_db;
    s->k_deess_thr_lin = db_to_lin_f(sf_clampf(s->deess_thresh_db, -120.0f, 24.0f));
    s->k_deess_gmax = db_to_lin_f(-s->k_deess_max_db);
    s->k_makeup_lin = db_to_lin_f(s->k_makeup_db);

    s->coeffs_valid = 1;
}

/* ---------- metering ---------- */
int sf_meter_open(SfState *s, const char *path)
{
    if (!s || !path || !*path) return -1;
    sf_meter_close(s);

    const int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)sizeof(SfMeter)) != 0) { close(fd); return -1; }

    void *mem = mmap(NULL, sizeof(SfMeter), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd); /* the mapping is what keeps it alive */
    if (mem == MAP_FAILED) return -1;

    SfMeter *m = (SfMeter *)mem;
    /* Zero whatever a previous instance left in the file: stale levels from
     * an earlier run are not this instance's measurements. */
    memset(m, 0, sizeof(*m));
    m->magic = SF_METER_MAGIC;
    m->seq = 0;
    m->active = 0;
    m->bypassed = 0;
    m->ch = s->ch;
    m->fs = s->fs;
    s->meter = m;
    return 0;
}

void sf_meter_close(SfState *s)
{
    if (!s || !s->meter) return;
    /* Say so before the mapping goes: a reader that sees active=0 with a bumped
     * sequence knows the chain stopped rather than went quiet. */
    s->meter->active = 0;
    s->meter->bypassed = 0;
    s->meter->seq++;
    munmap((void *)s->meter, sizeof(SfMeter));
    s->meter = NULL;
}

/* Flag the shared meter without touching its level windows: the bypass path
 * does not run the DSP, so the meter has to say why the levels are stale. */
void sf_meter_bypass(SfState *s, int bypassed)
{
    if (!s || !s->meter) return;
    s->meter->active = 1;
    s->meter->bypassed = bypassed ? 1 : 0;
    s->meter->seq++;
}

static void meter_write_params(SfState *s, SfMeter *m)
{
    m->comp_thresh_db = s->comp_thresh_db;
    m->gate_thresh_db = s->gate_thresh_db;
    m->lim_ceiling_db = s->lim_ceiling_db;
    m->comp_makeup_db = s->comp_makeup_db;
    m->ch = s->ch;
    m->fs = s->fs;

    /* The parameters in force, straight out of the state the chain is running: if
     * the config file set the wrong port, these are the values that prove it. */
    m->applied[0] = s->hpf_hz;
    m->applied[1] = s->mud_db;
    m->applied[2] = s->pres_hz;
    m->applied[3] = s->pres_db;
    m->applied[4] = s->clar_db;
    m->applied[5] = s->deess_max_db;
    m->applied[6] = s->deess_thresh_db;
    m->applied[7] = s->comp_thresh_db;
    m->applied[8] = s->comp_ratio;
    m->applied[9] = s->comp_attack_ms;
    m->applied[10] = s->comp_release_ms;
    m->applied[11] = s->comp_release_tail_ms;
    m->applied[12] = s->comp_makeup_db;
    m->applied[13] = s->comp_knee_db;
    m->applied[14] = s->gate_thresh_db;
    m->applied[15] = s->gate_ratio;
    m->applied[16] = s->gate_floor_db;
    m->applied[17] = s->lim_ceiling_db;
    m->bypassed = s->bypass;
}

void sf_meter_publish_params(SfState *s)
{
    SfMeter *m = s ? s->meter : NULL;
    if (!m) return;
    m->seq++;
    /* Instantiated and reading its ports: the chain exists, even if nothing is
     * being played through it yet. */
    m->active = 1;
    meter_write_params(s, m);
    m->seq++;
}

static void meter_publish(SfState *s)
{
    SfMeter *m = s->meter;
    if (!m || s->m_frames <= 0) return;

    const double n = (double)s->m_frames * (double)s->ch;
    const double in_ms = s->m_in_sq / (n > 0.0 ? n : 1.0);
    const double out_ms = s->m_out_sq / (n > 0.0 ? n : 1.0);

#define WAVG_DB(num, den) ((den) > 1e-20 ? (num) / (den) : 0.0)
    const double gate_avg = WAVG_DB(s->m_gate_wdb, s->m_gate_w);
    const double comp_avg = WAVG_DB(s->m_comp_wdb, s->m_comp_w);
    const double lim_avg = WAVG_DB(s->m_lim_wdb, s->m_lim_w);
    const double deess_avg = WAVG_DB(s->m_deess_w, s->m_deess_w_in);
#undef WAVG_DB

    m->seq++; /* even = stable; a reader that sees an odd value reads again */
    m->active = 1;
    m->ch = s->ch;
    m->fs = s->fs;
    m->in_peak_db = sf_lin_to_db(s->m_in_peak);
    m->in_rms_db = sf_lin_to_db(sqrt(in_ms));
    m->out_peak_db = sf_lin_to_db(s->m_out_peak);
    m->out_rms_db = sf_lin_to_db(sqrt(out_ms));
    m->gate_avg_db = (float)gate_avg;
    m->gate_peak_db = s->m_gate_db;
    m->deess_avg_db = (float)deess_avg;
    m->deess_peak_db = s->m_deess_db;
    m->comp_avg_db = (float)comp_avg;
    m->comp_peak_db = s->m_comp_db;
    m->comp_makeup_db = s->comp_makeup_db;
    m->lim_avg_db = (float)lim_avg;
    m->lim_peak_db = s->m_lim_db;
    meter_write_params(s, m);
    m->seq++;

    s->m_frames = 0;
    s->m_in_sq = s->m_out_sq = 0.0;
    s->m_gate_w = s->m_gate_wdb = 0.0;
    s->m_comp_w = s->m_comp_wdb = 0.0;
    s->m_lim_w = s->m_lim_wdb = 0.0;
    s->m_deess_w = s->m_deess_w_in = 0.0;
    s->m_in_peak = s->m_out_peak = 0.0f;
    s->m_gate_db = s->m_deess_db = s->m_comp_db = s->m_lim_db = 0.0f;
}

/* ---------- processing ---------- */

/* The compressor's static curve: gain change in dB for a level in dB. Shared
 * nowhere else now that the ballistics live in the gain domain -- the old
 * per-block two-stage decision read it once per 32 frames to pick a detector
 * coefficient; the two-stage release below compares smoothed reductions. */
static inline float comp_static_f(float level_db, float thresh, float knee,
                                  float inv_ratio_m1)
{
    const float over = level_db - thresh;
    const float half = 0.5f * knee;
    if (over <= -half) return 0.0f;
    if (over < half) {
        const float x = over + half;
        return inv_ratio_m1 * x * x / (2.0f * knee);
    }
    return inv_ratio_m1 * over;
}

/* Safety clipper for residual overshoot above the limiter ceiling. Linear
 * below 95 % of the ceiling, then a tanh shoulder that is C1-continuous at
 * the join (both value and slope) and asymptotically bounded by the ceiling,
 * so the brickwall guarantee holds by construction and the rare sample that
 * reaches it is rounded instead of chopped. */
static inline float soft_clip_f(float x, float ceil)
{
    const float ax = fabsf(x);
    const float knee_x = 0.95f * ceil;
    if (ax <= knee_x) return x;
    const float a = knee_x + 0.05f * ceil * tanhf((ax - knee_x) / (0.05f * ceil));
    return x < 0.0f ? -a : a;
}

void sf_process(SfState *s, float *buf, int frames)
{
    if (!s->inited || frames <= 0) return;
    if (!s->coeffs_valid) sf_apply(s);

    const int ch = s->ch;
    for (int i = 0; i < frames; i++) {
        float *fr = buf + (size_t)i * ch;
        float xin[SF_MAXCH];
        float lvl_in = 0.0f;

        for (int c = 0; c < ch; c++) {
            xin[c] = fr[c];
            const float a = fabsf(xin[c]);
            if (a > lvl_in) lvl_in = a;
        }

        /* ----- gate / downward expander -----
         * Peak envelope with hold: while the detector is above threshold the
         * envelope is not allowed to fall, and for 90 ms after that it is
         * frozen entirely, so a word's tail (and the pattern of a syllable)
         * does not get chopped by the release. The gain itself is smoothed
         * in dB: closing in 4 ms, opening in 20 ms. */
        if (s->gate_on && lvl_in >= s->k_gate_thr_lin)
            s->gate_hold = s->gate_hold_samples;
        if (lvl_in > s->env_gate)
            s->env_gate += (lvl_in - s->env_gate) * s->k_gate_att;
        else if (s->gate_hold > 0)
            s->gate_hold--;
        else
            s->env_gate += (lvl_in - s->env_gate) * s->k_gate_rel;

        float gdb = 0.0f;
        /* env below threshold in dB is env below the threshold in linear,
         * so the log (and the exp below when the gain is unity) is only
         * needed in the quiet stretches where the expander is working. */
        if (s->gate_on && s->env_gate < s->k_gate_thr_lin) {
            const float edb = lin_to_db_f(s->env_gate);
            gdb = (edb - s->k_gate_thr_db) * s->k_gate_ratio_m1;
            if (gdb < s->k_gate_floor_db) gdb = s->k_gate_floor_db;
        }
        float gg = s->gate_gain_db;
        gg += (gdb - gg) * (gdb < gg ? s->k_gate_att_g : s->k_gate_rel_g);
        if (gdb == 0.0f && fabsf(gg) < 1e-4f) gg = 0.0f; /* snap: <0.001 dB */
        s->gate_gain_db = gg;
        const float gate_lin = gg == 0.0f ? 1.0f : db_to_lin_f(gg);
        s->gate_gain = gate_lin;

        /* ----- tonal shaping + de-esser detector/shelf branches ----- */
        float y[SF_MAXCH], vv[SF_MAXCH], shelfv[SF_MAXCH] = {0.0f, 0.0f};
        float band_lvl = 0.0f;
        for (int c = 0; c < ch; c++) {
            float v = xin[c] * gate_lin;
            if (s->hpf_on) {
                v = bq_run(&s->c_hpf1, &s->s_hpf1, v, c);
                v = bq_run(&s->c_hpf2, &s->s_hpf2, v, c);
            }
            if (s->mud_on)  v = bq_run(&s->c_mud,  &s->s_mud,  v, c);
            if (s->pres_on) v = bq_run(&s->c_pres, &s->s_pres, v, c);
            if (s->clar_on) v = bq_run(&s->c_clar, &s->s_clar, v, c);
            vv[c] = v;
            y[c] = v;
            if (s->deess_on) {
                const float b = bq_run(&s->c_bp, &s->s_bp, v, c);
                const float ab = fabsf(b);
                if (ab > band_lvl) band_lvl = ab;
                shelfv[c] = bq_run(&s->c_hs, &s->s_hs, v, c);
            }
        }

        /* ----- de-esser -----
         * Envelope (peak, 1.5 ms / 60 ms) -> reduction target -> reduction
         * smoothed in dB -> mix factor between dry and the static max-cut
         * shelf. At the shelf plateau the mixed gain is exactly the desired
         * gain: mix = (g_desired - 1) / (g_max - 1). Everything is a scalar
         * per sample; the shelf coefficients never move. */
        if (s->deess_on) {
            s->env_bp += (band_lvl - s->env_bp) *
                         (band_lvl > s->env_bp ? s->k_deess_env_att : s->k_deess_env_rel);
            float red = 0.0f;
            if (s->env_bp > s->k_deess_thr_lin) { /* log only above threshold */
                const float bdb = lin_to_db_f(s->env_bp);
                red = (bdb - s->k_deess_thr_db) * 1.6f;
                if (red > s->k_deess_max_db) red = s->k_deess_max_db;
            }
            float prev = s->deess_red_db;
            s->deess_red_db = prev + (red - prev) *
                                        (red > prev ? s->k_deess_red_att : s->k_deess_red_rel);
            if (red == 0.0f && s->deess_red_db < 0.001f) s->deess_red_db = 0.0f;
            float mix = 0.0f;
            if (s->deess_red_db > 0.0f) {
                const float gdes = db_to_lin_f(-s->deess_red_db);
                mix = (gdes - 1.0f) / (s->k_deess_gmax - 1.0f);
                mix = sf_clampf(mix, 0.0f, 1.0f);
            }
            for (int c = 0; c < ch; c++)
                y[c] = vv[c] + mix * (shelfv[c] - vv[c]);
        }

        /* ----- compressor -----
         * Detector: branching mean-square envelope (fast, fixed fractions of
         * the declared times). Gain: static curve, then attack/release
         * smoothing of the reduction in dB -- two-stage when a tail is
         * configured: fast until half the peak reduction is recovered (the
         * reference is a peak-held, slowly-decaying copy of the smoothed
         * reduction), then the slow stage. */
        float lvl = 0.0f;
        for (int c = 0; c < ch; c++) {
            const float a = fabsf(y[c]);
            if (a > lvl) lvl = a;
        }
        const float sq = lvl * lvl;
        s->env_comp += (sq - s->env_comp) *
                       (sq > s->env_comp ? s->k_det_att : s->k_det_rel);
        const float level_db = ms_to_db_f(s->env_comp);
        const float target_gr = comp_static_f(level_db, s->k_comp_thr,
                                              s->k_comp_knee, s->k_inv_ratio_m1);
        float gr = s->comp_gr_db;
        if (target_gr < gr) {
            gr += (target_gr - gr) * s->k_comp_att;
        } else {
            float kc = s->k_comp_rel;
            if (s->tail_on && gr > 0.5f * s->comp_red_ref_db)
                kc = s->k_comp_rel_slow;
            gr += (target_gr - gr) * kc;
            if (target_gr == 0.0f && fabsf(gr) < 1e-4f) gr = 0.0f;
        }
        if (s->tail_on) {
            if (gr < s->comp_red_ref_db)
                s->comp_red_ref_db = gr;
            else
                s->comp_red_ref_db += (gr - s->comp_red_ref_db) * s->k_comp_rel_slow;
        }
        s->comp_gr_db = gr;
        const float cgain = gr == 0.0f ? s->k_makeup_lin
                                       : db_to_lin_f(gr + s->k_makeup_db);

        /* ----- look-ahead brickwall limiter ----- */
        float pk = 0.0f;
        for (int c = 0; c < ch; c++) {
            const float v = fabsf(y[c] * cgain);
            if (v > pk) pk = v;
        }

        /* Monotonic deque: running max over the last delay_frames+1 samples,
         * including the current one. The window must include the sample
         * that is delay_frames old, because that is the sample being
         * written out below: expiring it here (the old `<= t - delay`)
         * meant an isolated peak never limited itself. Indices are masks
         * (dq_cap is a power of two), not divisions. */
        const int mask = s->dq_mask;
        while (s->dq_len > 0) {
            const int last = (s->dq_head + s->dq_len - 1) & mask;
            if (s->dq_val[last] <= pk) s->dq_len--;
            else break;
        }
        {
            const int pos = (s->dq_head + s->dq_len) & mask;
            s->dq_val[pos] = pk;
            s->dq_idx[pos] = s->t;
            s->dq_len++;
        }
        while (s->dq_len > 0 && s->dq_idx[s->dq_head] < s->t - s->delay_frames) {
            s->dq_head = (s->dq_head + 1) & mask;
            s->dq_len--;
        }
        const float winmax = s->dq_val[s->dq_head];

        float target_lgr = 0.0f;
        if (winmax > s->k_lim_ceil_lin)
            target_lgr = -lin_to_db_f(winmax / s->k_lim_ceil_lin);
        float lgr = s->lim_gr_db;
        if (target_lgr < lgr) {
            lgr += (target_lgr - lgr) * s->k_lim_att;
        } else {
            lgr += (target_lgr - lgr) * s->k_lim_rel;
            if (target_lgr == 0.0f && fabsf(lgr) < 1e-4f) lgr = 0.0f;
        }
        s->lim_gr_db = lgr;
        const float lim_lin = lgr == 0.0f ? 1.0f : db_to_lin_f(lgr);
        s->lim_gain = lim_lin;

        /* delayed read, then store the current post-comp sample */
        float *slot = s->delay + (size_t)s->delay_pos * ch;
        for (int c = 0; c < ch; c++) {
            const float pre = y[c] * cgain;
            float out = slot[c] * lim_lin; /* sample from delay_frames ago */
            slot[c] = pre;                 /* store current post-comp */
            out = soft_clip_f(out, s->k_lim_ceil_lin);
            fr[c] = out;
        }
        s->delay_pos++;
        if (s->delay_pos >= s->delay_frames) s->delay_pos = 0;
        s->t++;

        /* ----- meters: energy-weighted average gain plus the worst sample
         *       in the window, per stage. The gains are already in dB, so
         *       the hot loop needs no log10 for them any more. ----- */
        if (s->meter) {
            double xin_e = 0.0, out_e = 0.0;
            for (int c = 0; c < ch; c++) {
                const float a = fabsf(fr[c]);
                if (a > s->m_out_peak) s->m_out_peak = a;
                out_e += (double)fr[c] * (double)fr[c];
                const float ai = fabsf(xin[c]);
                if (ai > s->m_in_peak) s->m_in_peak = ai;
                xin_e += (double)xin[c] * (double)xin[c];
            }
            s->m_in_sq += xin_e;
            s->m_out_sq += out_e;

            const float g_db = s->gate_gain_db;
            s->m_gate_wdb += (double)g_db * xin_e;
            s->m_gate_w += xin_e;
            if (g_db < s->m_gate_db) s->m_gate_db = g_db;

            const float c_db = gr; /* reduction only, no makeup */
            const double sq_w = (double)sq;
            s->m_comp_wdb += (double)c_db * sq_w;
            s->m_comp_w += sq_w;
            if (c_db < s->m_comp_db) s->m_comp_db = c_db;

            const float l_db = lgr;
            const double pk_w = (double)pk * (double)pk;
            s->m_lim_wdb += (double)l_db * pk_w;
            s->m_lim_w += pk_w;
            if (l_db < s->m_lim_db) s->m_lim_db = l_db;

            s->m_deess_w += (double)s->deess_red_db * xin_e;
            s->m_deess_w_in += xin_e;
            if (s->deess_red_db > s->m_deess_db) s->m_deess_db = s->deess_red_db;

            s->m_frames++;
        }

        /* denormal flush on the filter/envelope states */
        if (s->hpf_on) { flush_bq(&s->s_hpf1, ch); flush_bq(&s->s_hpf2, ch); }
        if (s->mud_on)  flush_bq(&s->s_mud, ch);
        if (s->pres_on) flush_bq(&s->s_pres, ch);
        if (s->clar_on) flush_bq(&s->s_clar, ch);
        if (s->deess_on) { flush_bq(&s->s_bp, ch); flush_bq(&s->s_hs, ch); }
        if (fabsf(s->env_gate) < 1e-18f) s->env_gate = 0.0f;
        if (fabsf(s->env_comp) < 1e-18f) s->env_comp = 0.0f;
        if (fabsf(s->env_bp) < 1e-18f) s->env_bp = 0.0f;
    }

    /* One publish per ~80 ms window: any more often and the numbers are a
     * single quantum of noise, any less and a meter feels detached. */
    if (s->meter && s->m_frames >= s->fs / 12)
        meter_publish(s);
}

/* ---------- metering helpers ---------- */
float sf_buf_peak(const float *buf, int frames, int ch)
{
    float p = 0.0f;
    for (size_t i = 0, n = (size_t)frames * (ch > 0 ? ch : 0); i < n; i++) {
        const float a = fabsf(buf[i]);
        if (a > p) p = a;
    }
    return p;
}

float sf_buf_rms(const float *buf, int frames, int ch)
{
    double acc = 0.0;
    const size_t n = (size_t)frames * (ch > 0 ? ch : 0);
    if (!n) return 0.0f;
    for (size_t i = 0; i < n; i++) acc += (double)buf[i] * buf[i];
    return (float)sqrt(acc / (double)n);
}
