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
    float comp_thresh_db;    /* compressor threshold (RMS dBFS)         */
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
    float env_comp;
    /* Peak of the compressor's reduction, in dB (<= 0): the fast release stage
     * runs until the reduction is back to half of this, then the slow stage takes
     * over. Only moved when a release tail is configured. */
    float comp_red_ref_db;
    float env_bp;          /* de-esser band envelope (linear) */
    float deess_red_db;    /* current shelf reduction (positive dB) */
    float deess_design_db; /* the reduction the shelf was last designed for */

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

/* Allocate/initialise state for fs / channels. Returns 0 on success. */
int  sf_init(SfState *s, int fs, int ch);
void sf_free(SfState *s);
/* Recompute coefficients after changing parameters. */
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
