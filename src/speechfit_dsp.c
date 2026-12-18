/* speechfit_dsp.c - speech-optimised compressor / limiter DSP core
 *
 * Chain:  gate/expander -> 4th-order HPF -> mud cut -> presence lift
 *         -> consonant lift -> dynamic de-esser -> RMS compressor
 *         -> look-ahead brickwall limiter
 *
 * Design goals: intelligibility of speech (presence region 2-4 kHz),
 * controlled dynamic range, no clipping, low latency (5 ms limiter
 * look-ahead only), stable at any sample rate.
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

enum { BQ_LPF = 0, BQ_HPF, BQ_PEAK, BQ_HSHELF, BQ_LSHELF, BQ_BPF };

double sf_db_to_lin(double db) { return pow(10.0, db / 20.0); }
double sf_lin_to_db(double lin) { return 20.0 * log10(lin > 1e-12 ? lin : 1e-12); }

/* ---------- biquad design (RBJ cookbook) ---------- */
static void bq_design(SfBqC *c, int type, double fs, double f0, double q, double gain_db)
{
    if (f0 < 5.0) f0 = 5.0;
    if (f0 > fs * 0.45) f0 = fs * 0.45;
    if (q < 0.05) q = 0.05;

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

/* ---------- life cycle ---------- */
int sf_init(SfState *s, int fs, int ch)
{
    if (ch < 1 || ch > SF_MAXCH || fs < 8000) return -1;
    memset(s, 0, sizeof(*s));
    s->fs = fs;
    s->ch = ch;

    int la = (int)lround(5.0 * 0.001 * fs);
    if (la < 8) la = 8;
    s->delay_frames = la;
    s->delay = (float *)calloc((size_t)la * ch, sizeof(float));
    s->dq_cap = la + 2;
    s->dq_val = (float *)calloc((size_t)s->dq_cap, sizeof(float));
    s->dq_idx = (long *)calloc((size_t)s->dq_cap, sizeof(long));
    if (!s->delay || !s->dq_val || !s->dq_idx) { sf_free(s); return -1; }

    s->gate_gain = 1.0f;
    s->lim_gain = 1.0f;
    s->inited = 1;
    return 0;
}

void sf_free(SfState *s)
{
    free(s->delay);      s->delay = NULL;
    free(s->dq_val);     s->dq_val = NULL;
    free(s->dq_idx);     s->dq_idx = NULL;
}

void sf_apply(SfState *s)
{
    const double fs = (double)s->fs;

    if (s->hpf_hz > 1.0f) {
        /* 4th-order Butterworth as two cascaded biquads */
        bq_design(&s->c_hpf1, BQ_HPF, fs, s->hpf_hz, 0.54119610, 0.0);
        bq_design(&s->c_hpf2, BQ_HPF, fs, s->hpf_hz, 1.30656296, 0.0);
    } else {
        bq_design(&s->c_hpf1, BQ_PEAK, fs, 1000.0, 0.5, 0.0); /* flat */
        bq_design(&s->c_hpf2, BQ_PEAK, fs, 1000.0, 0.5, 0.0);
    }
    bq_design(&s->c_mud,   BQ_PEAK, fs, s->mud_hz,  0.80, (double)s->mud_db);
    bq_design(&s->c_pres,  BQ_PEAK, fs, s->pres_hz, 1.00, (double)s->pres_db);
    bq_design(&s->c_clar,  BQ_PEAK, fs, s->clar_hz, 1.20, (double)s->clar_db);
    bq_design(&s->c_bp,    BQ_BPF,  fs, s->deess_hz, 0.90, 0.0);
    bq_design(&s->c_hs,    BQ_HSHELF, fs, s->deess_hz, 0.707, -(double)s->deess_red_db);
    s->deess_design_db = s->deess_red_db;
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

/* The compressor's static curve: gain change in dB for a level in dB. Shared by
 * the per-sample path and the per-block release decision below, so the two can
 * never read a different knee law. */
static double comp_static_db(double level_db, double thresh, double knee,
                             double inv_ratio_m1)
{
    const double over = level_db - thresh;
    if (over <= -knee * 0.5) return 0.0;
    if (over < knee * 0.5)
        return inv_ratio_m1 * (over + knee * 0.5) * (over + knee * 0.5) / (2.0 * knee);
    return inv_ratio_m1 * over;
}

void sf_process(SfState *s, float *buf, int frames)
{
    if (!s->inited || frames <= 0) return;

    const int ch = s->ch;
    const double fs = (double)s->fs;

    const double gc_att = ms_coef(1.0, s->fs);      /* gate detector  */
    const double gc_rel = ms_coef(150.0, s->fs);
    const double gs_att = ms_coef(4.0, s->fs);      /* gate gain ramp */
    const double gs_rel = ms_coef(60.0, s->fs);
    const double c_att = ms_coef((double)s->comp_attack_ms, s->fs);
    const double c_rel = ms_coef((double)s->comp_release_ms, s->fs);
    /* The slow stage of a two-stage release, when one is configured. */
    const int rel_tail_on = s->comp_release_tail_ms > 1.0f;
    const double c_rel_slow = rel_tail_on
                                  ? ms_coef((double)s->comp_release_tail_ms, s->fs)
                                  : c_rel;
    const double d_att = ms_coef(1.5, s->fs);       /* de-esser det.  */
    const double d_rel = ms_coef(60.0, s->fs);
    const double l_rel = ms_coef((double)s->lim_release_ms, s->fs);
    const double lim_ceil = sf_db_to_lin(s->lim_ceiling_db);

    /* The de-esser shelf is designed once per host block, at this call
     * boundary, not inside the 32-sample sub-blocks: redesigning mid-block
     * steps the coefficients while the block is running. The sub-blocks keep
     * smoothing s->deess_red_db; the next block designs the new target. */
    if (fabsf(s->deess_red_db - s->deess_design_db) > 0.01f) {
        bq_design(&s->c_hs, BQ_HSHELF, fs, s->deess_hz, 0.707,
                  -(double)s->deess_red_db);
        s->deess_design_db = s->deess_red_db;
    }

    const double ratio = s->comp_ratio > 1.0f ? s->comp_ratio : 1.0f;
    const double knee = s->comp_knee_db > 0.1f ? s->comp_knee_db : 0.1f;
    const double inv_ratio_m1 = (1.0 / ratio) - 1.0;
    const double makeup = s->comp_makeup_db;

    const int gate_on = s->gate_thresh_db > -89.0f;
    const double grace = s->gate_ratio > 1.0f ? s->gate_ratio : 1.0f;
    const double gfloor = s->gate_floor_db > 0.0f ? -s->gate_floor_db : 0.0;

    int i = 0;
    while (i < frames) {
        int n = frames - i;
        if (n > 32) n = 32;

        /* --- compressor release stage, chosen once per block ---
         * A two-stage release (the T4 cell's: fast to about half the reduction,
         * slow for the rest) is a property of the *recovery*, not of a sample, so
         * it is decided here: the reduction the envelope is asking for now against
         * half of the deepest reduction this state has seen recently. Both are
         * <= 0 dB, so "more than half recovered" is `red_now > ref / 2`. */
        double c_rel_blk = c_rel;
        if (rel_tail_on) {
            const double env_db = sf_lin_to_db(sqrt((double)s->env_comp));
            const double red_now = comp_static_db(env_db, (double)s->comp_thresh_db,
                                                  knee, inv_ratio_m1);
            if (red_now > 0.5 * (double)s->comp_red_ref_db)
                c_rel_blk = c_rel_slow;
        }

        /* --- de-esser gain, refreshed every 32 frames --- */
        if (s->env_bp > 1e-9f) {
            const double bdb = sf_lin_to_db(s->env_bp);
            double red = 0.0;
            if (bdb > (double)s->deess_thresh_db) {
                red = (bdb - (double)s->deess_thresh_db) * 1.6;
                if (red > (double)s->deess_max_db) red = (double)s->deess_max_db;
            }
            float prev = s->deess_red_db;
            /* fast to reduce, slower to restore; the shelf itself is designed
             * once per host block in sf_process(), not here. */
            s->deess_red_db = (float)(prev + (red - prev) * (red > prev ? 0.55 : 0.12));
        }

        for (int k = 0; k < n; k++) {
            float *fr = buf + (size_t)(i + k) * ch;
            float xin[SF_MAXCH];
            float lvl_in = 0.0f;

            for (int c = 0; c < ch; c++) {
                xin[c] = fr[c];
                const float a = fabsf(xin[c]);
                if (a > lvl_in) lvl_in = a;
            }

            /* ----- gate / downward expander ----- */
            s->env_gate += (float)((lvl_in - s->env_gate) *
                                   (lvl_in > s->env_gate ? gc_att : gc_rel));
            double gdb = 0.0;
            if (gate_on) {
                const double edb = sf_lin_to_db(s->env_gate);
                if (edb < (double)s->gate_thresh_db) {
                    gdb = (edb - (double)s->gate_thresh_db) * (grace - 1.0);
                    if (gdb < gfloor) gdb = gfloor;
                }
            }
            const float gtarget = (float)sf_db_to_lin(gdb);
            s->gate_gain += (float)((gtarget - s->gate_gain) *
                                    (gtarget < s->gate_gain ? gs_att : gs_rel));

            /* ----- tonal shaping ----- */
            float y[SF_MAXCH];
            float band_lvl = 0.0f;
            for (int c = 0; c < ch; c++) {
                float v = xin[c] * s->gate_gain;
                v = bq_run(&s->c_hpf1, &s->s_hpf1, v, c);
                v = bq_run(&s->c_hpf2, &s->s_hpf2, v, c);
                v = bq_run(&s->c_mud,  &s->s_mud,  v, c);
                v = bq_run(&s->c_pres, &s->s_pres, v, c);
                v = bq_run(&s->c_clar, &s->s_clar, v, c);
                float b = bq_run(&s->c_bp, &s->s_bp, v, c);
                if (fabsf(b) > band_lvl) band_lvl = fabsf(b);
                y[c] = bq_run(&s->c_hs, &s->s_hs, v, c);
            }
            s->env_bp += (float)((band_lvl - s->env_bp) *
                                 (band_lvl > s->env_bp ? d_att : d_rel));

            /* ----- compressor ----- */
            float lvl = 0.0f;
            for (int c = 0; c < ch; c++) {
                const float a = fabsf(y[c]);
                if (a > lvl) lvl = a;
            }
            const float sq = lvl * lvl;
            s->env_comp += (float)((sq - s->env_comp) *
                                   (sq > s->env_comp ? c_att : c_rel_blk));
            const double rdb = sf_lin_to_db(sqrt((double)s->env_comp));
            const double cgdb = comp_static_db(rdb, (double)s->comp_thresh_db, knee,
                                               inv_ratio_m1);
            if (rel_tail_on) {
                /* The reference is the peak of the reduction: instant up, and down
                 * at the slow rate, so a loud passage keeps its slow tail long
                 * after the fast stage has done its half. */
                if (cgdb < (double)s->comp_red_ref_db)
                    s->comp_red_ref_db = (float)cgdb;
                else
                    s->comp_red_ref_db += (float)((cgdb - (double)s->comp_red_ref_db)
                                                  * c_rel_slow);
            }
            const float cgain = (float)sf_db_to_lin(cgdb + makeup);

            /* ----- look-ahead brickwall limiter ----- */
            float pk = 0.0f;
            for (int c = 0; c < ch; c++) {
                const float v = fabsf(y[c] * cgain);
                if (v > pk) pk = v;
            }

            /* monotonic deque: running max over the last delay_frames samples */
            const int cap = s->dq_cap;
            while (s->dq_len > 0) {
                const int last = (s->dq_head + s->dq_len - 1) % cap;
                if (s->dq_val[last] <= pk) s->dq_len--;
                else break;
            }
            const int pos = (s->dq_head + s->dq_len) % cap;
            s->dq_val[pos] = pk;
            s->dq_idx[pos] = s->t;
            s->dq_len++;
            while (s->dq_len > 0 && s->dq_idx[s->dq_head] <= s->t - s->delay_frames) {
                s->dq_head = (s->dq_head + 1) % cap;
                s->dq_len--;
            }
            const float winmax = s->dq_val[s->dq_head];

            float gtarget_l = 1.0f;
            if (winmax > lim_ceil) gtarget_l = (float)(lim_ceil / winmax);
            if (gtarget_l < s->lim_gain) s->lim_gain = gtarget_l;
            else s->lim_gain += (float)((gtarget_l - s->lim_gain) * l_rel);
            if (s->lim_gain < 0.0f) s->lim_gain = 0.0f;

            /* delayed read, then store the current post-comp sample */
            float *slot = s->delay + (size_t)s->delay_pos * ch;
            for (int c = 0; c < ch; c++) {
                float out = slot[c] * s->lim_gain; /* sample from delay_frames ago */
                slot[c] = y[c] * cgain;            /* store current post-comp */
                if (out > (float)lim_ceil) out = (float)lim_ceil;
                else if (out < -(float)lim_ceil) out = -(float)lim_ceil;
                fr[c] = out;
            }
            s->delay_pos++;
            if (s->delay_pos >= s->delay_frames) s->delay_pos = 0;
            s->t++;

            /* ----- meters: energy-weighted average gain plus the worst sample
             *       in the window, per stage ----- */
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

                const double gg = (double)s->gate_gain;
                const float g_db = (float)sf_lin_to_db(gg);
                s->m_gate_wdb += (double)g_db * xin_e;
                s->m_gate_w += xin_e;
                if (g_db < s->m_gate_db) s->m_gate_db = g_db;

                const float c_db = (float)cgdb; /* reduction only, no makeup */
                const double sq_w = (double)sq;
                s->m_comp_wdb += (double)c_db * sq_w;
                s->m_comp_w += sq_w;
                if (c_db < s->m_comp_db) s->m_comp_db = c_db;

                const double lg = (double)s->lim_gain;
                const float l_db = (float)sf_lin_to_db(lg);
                const double pk_w = (double)pk * (double)pk;
                s->m_lim_wdb += (double)l_db * pk_w;
                s->m_lim_w += pk_w;
                if (l_db < s->m_lim_db) s->m_lim_db = l_db;

                s->m_deess_w += (double)s->deess_red_db * xin_e;
                s->m_deess_w_in += xin_e;
                if (s->deess_red_db > s->m_deess_db) s->m_deess_db = s->deess_red_db;

                s->m_frames++;
            }

            /* denormal flush on the filter states */
            for (int c = 0; c < ch; c++) {
                if (fabsf(s->s_hpf1.z1[c]) < 1e-25f) s->s_hpf1.z1[c] = 0.0f;
                if (fabsf(s->s_hpf2.z1[c]) < 1e-25f) s->s_hpf2.z1[c] = 0.0f;
                if (fabsf(s->s_hs.z1[c]) < 1e-25f) s->s_hs.z1[c] = 0.0f;
            }
        }
        i += n;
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
    for (size_t i = 0, n = (size_t)frames * ch; i < n; i++) {
        const float a = fabsf(buf[i]);
        if (a > p) p = a;
    }
    return p;
}

float sf_buf_rms(const float *buf, int frames, int ch)
{
    double acc = 0.0;
    const size_t n = (size_t)frames * ch;
    if (!n) return 0.0f;
    for (size_t i = 0; i < n; i++) acc += (double)buf[i] * buf[i];
    return (float)sqrt(acc / (double)n);
}
