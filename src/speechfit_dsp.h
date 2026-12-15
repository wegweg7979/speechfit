/* speechfit_dsp.h - speech-optimised compressor / limiter DSP core
 * Pure C, no dependencies. Used by both the LADSPA plugin and the CLI.
 */
#ifndef SPEECHFIT_DSP_H
#define SPEECHFIT_DSP_H

#define SF_MAXCH 2

typedef struct { float b0, b1, b2, a1, a2; } SfBqC;
typedef struct { float z1[SF_MAXCH], z2[SF_MAXCH]; } SfBqS;

typedef struct {
    /* ---- parameters (human units) ---- */
    float hpf_hz;            /* high-pass cutoff, 0 disables            */
    float mud_hz, mud_db;    /* low-mid cut (mud)                       */
    float pres_hz, pres_db;  /* presence / intelligibility boost        */
    float clar_hz, clar_db;  /* consonant definition lift               */
    float deess_hz;          /* de-esser shelf corner                   */
    float deess_max_db;      /* max sibilance reduction (dB)            */
    float deess_thresh_db;   /* sibilance-band threshold                */
    float comp_thresh_db;    /* compressor threshold (RMS dBFS)         */
    float comp_ratio;
    float comp_attack_ms;
    float comp_release_ms;
    float comp_makeup_db;
    float comp_knee_db;
    float gate_thresh_db;    /* downward expander; <= -89 disables      */
    float gate_ratio;
    float gate_floor_db;     /* max downward gain (negative dB)         */
    float lim_ceiling_db;    /* brickwall ceiling (dBFS)                */
    float lim_lookahead_ms;
    float lim_release_ms;

    int fs;
    int ch;

    /* ---- state ---- */
    SfBqC c_hpf1, c_hpf2, c_mud, c_pres, c_clar, c_bp, c_hs;
    SfBqS s_hpf1, s_hpf2, s_mud, s_pres, s_clar, s_bp, s_hs;

    float env_gate, gate_gain;
    float env_comp;
    float env_bp;          /* de-esser band envelope (linear) */
    float deess_red_db;    /* current shelf reduction (positive dB) */

    float lim_env, lim_gain;

    /* lookahead delay (interleaved) */
    float *delay;
    int delay_frames, delay_pos;

    /* sliding-window maximum for the limiter (monotonic deque) */
    float *dq_val;
    long *dq_idx;
    int dq_head, dq_len, dq_cap;
    long t;

    int inited;
} SfState;

/* Allocate/initialise state for fs / channels. Returns 0 on success. */
int  sf_init(SfState *s, int fs, int ch);
void sf_free(SfState *s);
/* Recompute coefficients after changing parameters. */
void sf_apply(SfState *s);
/* Process `frames` interleaved frames in place. */
void sf_process(SfState *s, float *buf, int frames);
/* Convenience: process the same mono/stereo buffer twice-loudness-independent. */

/* helpers shared with the CLI/LADSPA wrappers */
double sf_db_to_lin(double db);
double sf_lin_to_db(double lin);
/* Peak / RMS boost estimate of a float buffer (true peak, dBFS) */
float sf_buf_peak(const float *buf, int frames, int ch);
float sf_buf_rms(const float *buf, int frames, int ch);

#endif
