/* speechfit_dsp.h - speech-optimised compressor / limiter DSP core
 * Pure C, no dependencies. Used by both the LADSPA plugin and the CLI.
 */
#ifndef SPEECHFIT_DSP_H
#define SPEECHFIT_DSP_H

#define SF_MAXCH 2

typedef struct { float b0, b1, b2, a1, a2; } SfBqC;
typedef struct { float z1[SF_MAXCH], z2[SF_MAXCH]; } SfBqS;

/* ---------- meters --------------------------------------------------------
 * The plugin publishes what the chain is doing into a small file that the GUI
 * maps and reads: in/out levels and the gain each stage is applying. One writer
 * (the plugin, inside PipeWire's process), any number of readers, no locks --
 * `seq` is incremented before and after each publish, so a reader can tell a
 * torn or incomplete update from a real one, and a `seq` that stops moving
 * means the chain is idle rather than the audio being quiet.
 *
 * The values are windowed, not per-sample: the writer publishes the worst case
 * over roughly 80 ms (highest peak, lowest gain), which is what a meter should
 * show anyway.
 */
#define SF_METER_MAGIC 0x53464d31u /* "SFM1" */

/* The parameters this instance actually received, in control-port order (the
 * same order `--emit-conf` writes them). They are published because the config
 * file can be wrong in a way nothing else can see: a control index that maps to a
 * different port silently sets another parameter, and the plugin would run to
 * spec with the wrong spec. */
#define SF_METER_PARAMS 18

typedef struct {
    unsigned int magic;
    volatile unsigned int seq;
    volatile int active;            /* 1 while a chain is processing audio */
    int ch, fs;
    float in_peak_db, in_rms_db;    /* what arrives at the chain */
    float out_peak_db, out_rms_db;  /* what leaves it, post-limiter */
    /* Each stage reports two numbers, because one alone lies. A peak detector on
     * a steady tone reports the expander slamming shut at every zero crossing
     * (true per sample, meaningless as "what is happening"); an average alone
     * hides a limiter catching one transient. So: `*_avg_db` is the gain
     * weighted by the energy that went through the stage -- the audible effect
     * over the window -- and `*_peak_db` is the worst sample in it. */
    float gate_avg_db, gate_peak_db;    /* downward expander, <= 0 */
    float deess_avg_db, deess_peak_db;  /* sibilance shelf reduction, >= 0 */
    float comp_avg_db, comp_peak_db;    /* compressor gain reduction, <= 0 */
    float comp_makeup_db;
    float lim_avg_db, lim_peak_db;      /* limiter gain reduction, <= 0 */
    float comp_thresh_db, gate_thresh_db, lim_ceiling_db;
    /* What the plugin was told, in control-port order: hpf, mud, pres_hz,
     * pres_db, clar, deess_max, deess_thresh, comp_thresh, comp_ratio,
     * comp_attack, comp_release, comp_release_tail, comp_makeup, comp_knee,
     * gate_thresh, gate_ratio, gate_floor, lim_ceiling. */
    float applied[SF_METER_PARAMS];
    int      bypassed;   /* 1 while the plugin is passing input straight through */
} SfMeter;

typedef struct {
    /* ---- parameters (human units) ---- */
    float hpf_hz;            /* high-pass cutoff, 0 disables            */
    float mud_hz, mud_db;    /* low-mid cut (mud)                       */
    float pres_hz, pres_db;  /* presence / intelligibility boost        */
    float clar_hz, clar_db;  /* consonant definition lift               */
    float deess_hz;          /* de-esser shelf corner                   */
    float deess_max_db;      /* max sibilance reduction (dB)            */
    float deess_thresh_db;   /* sibilance-band threshold                */
    float comp_thresh_db;    /* compressor threshold (detector dBFS)    */
    float comp_ratio;
    float comp_attack_ms;
    float comp_release_ms;
    /* Second stage of a two-stage release, in ms; 0 keeps one pole. The optical
     * cell releases quickly to about half the reduction and then slowly for the
     * rest, which is most of what an LA-2A sounds like. */
    float comp_release_tail_ms;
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

    int bypass;          /* 1 while the plugin is passing input straight through */

    /* ---- state ---- */
    SfBqC c_hpf1, c_hpf2, c_mud, c_pres, c_clar, c_bp, c_hs;
    SfBqS s_hpf1, s_hpf2, s_mud, s_pres, s_clar, s_bp, s_hs;

    float env_gate, gate_gain;
    /* Expander gain in dB (<= 0) and the hold counter that keeps the gate open
     * briefly after the detector was last above threshold. Smoothing the gain
     * in dB (not linear) makes the closing/opening rates level-independent and
     * keeps zipper noise out of the transitions. */
    float gate_gain_db;
    int   gate_hold;
    float env_comp;
    /* The compressor's smoothed gain reduction in dB (<= 0): the quantity the
     * declared attack/release actually time. env_comp is only the detector's
     * mean-square estimate; ballistics applied there (the old design) made the
     * effective attack roughly half the declared value in the amplitude domain
     * and made the release depend on how far above threshold the signal sat. */
    float comp_gr_db;
    /* Peak of the compressor's reduction, in dB (<= 0): the fast release stage
     * runs until the reduction is back to half of this, then the slow stage takes
     * over. Only moved when a release tail is configured. */
    float comp_red_ref_db;
    float env_bp;          /* de-esser band envelope (linear) */
    float deess_red_db;    /* current shelf reduction (positive dB) */

    float lim_gain;
    float lim_gr_db;       /* limiter gain reduction in dB (<= 0) */

    /* lookahead delay (interleaved) */
    float *delay;
    int delay_frames, delay_pos;

    /* sliding-window maximum for the limiter (monotonic deque). dq_cap is a
     * power of two so the ring indices are masks, not divisions: the old code
     * took `% cap` several times per sample, the single most expensive thing
     * the process loop did. */
    float *dq_val;
    long *dq_idx;
    int dq_head, dq_len, dq_cap, dq_mask;
    long t;

    int inited;

    /* ---- cached coefficients and stage enables (sf_apply) ----
     * Everything per-sample used to recompute its one-pole coefficient with
     * exp() on every host block and branch on raw parameters every sample.
     * sf_apply owns all of it now: call it after changing any parameter (it
     * was already required for the biquads). sf_process re-applies once if
     * the cache is cold, so a caller that forgot cannot freeze the envelopes
     * at zero coefficients. A stage whose gain is exactly 0 dB (or the
     * de-esser at 0 dB max) is skipped outright in the loop. */
    int   coeffs_valid;
    int   hpf_on, mud_on, pres_on, clar_on, gate_on, deess_on, tail_on;
    int   gate_hold_samples;
    float k_gate_att, k_gate_rel;          /* gate detector envelope     */
    float k_gate_att_g, k_gate_rel_g;      /* gate gain smoothing (dB)   */
    float k_det_att, k_det_rel;            /* compressor detector        */
    float k_comp_att, k_comp_rel, k_comp_rel_slow;
    float k_deess_env_att, k_deess_env_rel;
    float k_deess_red_att, k_deess_red_rel;
    float k_lim_att, k_lim_rel;
    float k_comp_thr, k_comp_knee, k_inv_ratio_m1, k_makeup_db;
    float k_gate_thr_db, k_gate_ratio_m1, k_gate_floor_db; /* floor <= 0 */
    float k_gate_thr_lin, k_lim_ceil_lin, k_deess_gmax;
    float k_deess_thr_db, k_deess_max_db, k_deess_thr_lin, k_makeup_lin;

    /* ---- meters (see SfMeter) ----
     * sf_init() clears the whole struct, so a state that is re-initialised --
     * which is what the plugin's LADSPA activate() does -- must be re-attached
     * with sf_meter_open() afterwards. The accumulation fields are only touched
     * while a meter is attached, so the plugin's hot path is unchanged without
     * one.
     */
    SfMeter *meter;
    double m_in_sq, m_out_sq;
    float m_in_peak, m_out_peak;
    /* Averages as the mean *in dB*, weighted by the energy that went through the
     * stage. Summing linear gains first would bias the result: the gain moves
     * with the signal, so the quiet moments get the same weight as the loud. */
    double m_gate_w, m_gate_wdb;
    double m_comp_w, m_comp_wdb;
    double m_lim_w, m_lim_wdb;
    double m_deess_w, m_deess_w_in;
    float m_gate_db, m_comp_db, m_deess_db, m_lim_db; /* worst sample in window */
    int m_frames;
} SfState;

/* Allocate/initialise state for fs / channels. Returns 0 on success. The
 * limiter look-ahead starts at 5 ms; set lim_lookahead_ms before sf_apply()
 * to size it differently (sf_apply reallocates the delay when it changes). */
int  sf_init(SfState *s, int fs, int ch);
void sf_free(SfState *s);
/* Recompute coefficients after changing parameters. Also sanitises the
 * parameters: a non-finite value from a misbehaving host resets that field
 * to a sane default instead of poisoning every filter state with NaNs. */
void sf_apply(SfState *s);
/* Process `frames` interleaved frames in place. */
void sf_process(SfState *s, float *buf, int frames);
/* Convenience: process the same mono/stereo buffer twice-loudness-independent. */

/* Attach/detach the meter file. Attach AFTER sf_init(), and again after every
 * re-initialisation (the struct is cleared). Returns 0 on success; a failure
 * only means no meters, never a broken chain. */
int  sf_meter_open(SfState *s, const char *path);
void sf_meter_close(SfState *s);
void sf_meter_bypass(SfState *s, int bypassed);
/* Publish only the parameters in force, without a processing window. The plugin
 * calls it once it has read its control ports, so the parameters a chain is
 * running are readable before any audio has flowed -- which is what makes a
 * mis-wired config visible (bin/chain-check) instead of silent. */
void sf_meter_publish_params(SfState *s);

/* helpers shared with the CLI/LADSPA wrappers */
double sf_db_to_lin(double db);
double sf_lin_to_db(double lin);
/* Peak / RMS boost estimate of a float buffer (true peak, dBFS) */
float sf_buf_peak(const float *buf, int frames, int ch);
float sf_buf_rms(const float *buf, int frames, int ch);

#endif
