/* speechfit_ladspa.c - LADSPA wrapper around the speechfit DSP core.
 *
 * Two classes:
 *   speechfit_stereo  (unique id 19001) 2 in / 2 out
 *   speechfit_mono    (unique id 19002) 1 in / 1 out
 *
 * All control ports are after the audio ports, so the control index base
 * differs per class; the CLI's --emit-conf writes the right indices.
 */
#include "ladspa_min.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "speechfit_dsp.h"
#include "speechfit_presets.h"
#include "speechfit_shared.h"
#include "glue_shared.h"

#define SF_CHUNK 512

/* ---- control port definitions (order is fixed) ---- */
enum {
    C_HPF = 0,
    C_MUD,
    C_PRES_HZ,
    C_PRES_DB,
    C_CLAR_DB,
    C_DEESS_MAX,
    C_DEESS_THR,
    C_COMP_THR,
    C_COMP_RATIO,
    C_COMP_ATT,
    C_COMP_REL,
    C_COMP_REL_TAIL,
    C_COMP_MAKEUP,
    C_COMP_KNEE,
    C_GATE_THR,
    C_GATE_RATIO,
    C_GATE_FLOOR,
    C_LIM_CEIL,
    C_BYPASS,
    C_COUNT
};

typedef struct {
    const char *name;
    LADSPA_PortRangeHintDescriptor hint;
    float lo, hi, def;
} CtrlDef;

/* The hint ranges MUST contain every value a preset or a saved user preset
 * can carry (speechfit_user.c's field ranges): hosts may clamp control
 * values to the hints, and read_live() below clamps to them too. They did
 * not -- Comp Attack bottomed at 0.5 ms while the 1176 preset asks for
 * 0.1 ms, so the live chain quietly ran a different attack than the CLI,
 * the config and the documentation all claimed. Keep the two tables in
 * step; the defaults here are the `speech` preset row. */
static const CtrlDef kCtrl[C_COUNT] = {
    { "Highpass Hz",        LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_LOGARITHMIC | LADSPA_HINT_DEFAULT_MIDDLE, 20.0f,    1000.0f,  85.0f },
    { "Mid Cut dB",         LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE,                        -12.0f,      6.0f,  -2.0f },
    { "Presence Hz",        LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_LOGARITHMIC | LADSPA_HINT_DEFAULT_MIDDLE, 500.0f,   8000.0f, 2800.0f },
    { "Presence dB",        LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                            -6.0f,     12.0f,   3.5f },
    { "Clarity dB",         LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                            -6.0f,     12.0f,   2.0f },
    { "De-ess Amount dB",   LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             0.0f,     12.0f,   5.0f },
    { "De-ess Threshold",   LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE,                        -60.0f,      0.0f, -30.0f },
    { "Comp Threshold dB",  LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE,                        -48.0f,      0.0f, -22.0f },
    { "Comp Ratio",         LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             1.0f,     20.0f,   3.0f },
    { "Comp Attack ms",     LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             0.05f,   100.0f,   8.0f },
    { "Comp Release ms",    LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE,                         10.0f,   2000.0f, 120.0f },
    { "Comp Release Tail ms", LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_0,                              0.0f,   5000.0f,   0.0f },
    { "Comp Makeup dB",     LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                            -12.0f,    30.0f,   6.0f },
    { "Comp Knee dB",       LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             0.0f,     24.0f,   6.0f },
    { "Gate Threshold dB",  LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_MIDDLE,                        -90.0f,      0.0f, -55.0f },
    { "Gate Ratio",         LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             0.5f,     10.0f,   1.5f },
    { "Gate Range dB",      LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_LOW,                             0.0f,     60.0f,  18.0f },
    { "Limiter Ceiling dB", LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_HIGH,                          -12.0f,      0.0f,  -1.5f },
    { "Bypass",               LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_0,                          0.0f,      1.0f,   0.0f },
};

typedef struct {
    SfState  dsp;
    int      ch;
    unsigned long fs;
    int      ready;
    float   last[C_COUNT];
    int     last_valid;
    LADSPA_Data *port[64];
    float   *tmp;
    /* Live parameters (see speechfit_shared.h): the plugin starts from its
     * control ports and switches to the shared block only when a writer updates
     * it while the chain is running, so no PipeWire restart is needed. */
    SfShared *shared;
    char     *shared_path;
    float     live[SF_PARAM_COUNT];
    int       have_live;
    unsigned  last_shared_seq;
    /* Where this instance publishes its meters, and why nothing else may share
     * the name: the sink chain and the mic chain both run this plugin, so each
     * class gets its own file and they never overwrite each other. */
    char    *meter_path;
} Plugin;

/* $SPEECHFIT_METER if set (tests point it at a scratch file), otherwise one file
 * per chain class in the runtime dir. NULL when there is nowhere to write, in
 * which case the plugin simply runs without meters. */
static char *meter_path_for(int ch)
{
    const char *explicit_path = getenv("SPEECHFIT_METER");
    if (explicit_path && *explicit_path) return strdup(explicit_path);

    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) return NULL;

    const char *name = (ch == 1) ? "/speechfit-meter-mic" : "/speechfit-meter-sink";
    const size_t n = strlen(runtime) + strlen(name) + 1;
    char *path = (char *)malloc(n);
    if (!path) return NULL;
    snprintf(path, n, "%s%s", runtime, name);
    return path;
}

/* Re-attach after (re)initialising the DSP: sf_init() clears the state, and with
 * it the meter pointer, so the plugin owns the path and reopens it. */
static void attach_meter(Plugin *p)
{
    if (p->meter_path) sf_meter_open(&p->dsp, p->meter_path);
}

/* The value of control port i in force: the live shared parameter when one has
 * been published since activate, otherwise the static control port (Bypass is
 * never live -- it stays the port). */
static float param_value(Plugin *p, int i)
{
    if (p->have_live && i < C_BYPASS) return p->live[i];
    const int base = p->ch * 2;
    return p->port[base + i] ? *p->port[base + i] : kCtrl[i].def;
}

/* Per chain class, like the meter files: the mono (mic) instance reads
 * speechfit-<uid>-mic.shared, the stereo (sink) instance the legacy file.
 * One file for both meant publishing a preset for one chain retuned the
 * other as a side effect. */
static char *shared_path_new(int ch)
{
    char buf[512];
    if (sf_shared_default_path_for(ch == 1 ? "mic" : "sink", buf, sizeof(buf)) != 0)
        return NULL;
    return strdup(buf);
}

static void attach_shared(Plugin *p)
{
    if (!p->shared_path) return;
    p->shared = sf_shared_open(p->shared_path, 1);
    p->have_live = 0;
    /* A shared file written before this chain started is NOT applied: the config
     * this instance was instantiated with is the truth at start. Only writes
     * after this point are live edits. */
    p->last_shared_seq = p->shared ? __atomic_load_n(&p->shared->seq, __ATOMIC_ACQUIRE) : 0;
}

static void apply_params(Plugin *p)
{
    SfState *s = &p->dsp;
#define PV(i) param_value(p, (i))
    s->hpf_hz           = PV(C_HPF);
    s->mud_hz           = 240.0f;
    s->mud_db           = PV(C_MUD);
    s->pres_hz          = PV(C_PRES_HZ);
    s->pres_db          = PV(C_PRES_DB);
    s->clar_hz          = 5500.0f;
    s->clar_db          = PV(C_CLAR_DB);
    s->deess_hz         = 6500.0f;
    s->deess_max_db     = PV(C_DEESS_MAX);
    s->deess_thresh_db  = PV(C_DEESS_THR);
    s->comp_thresh_db   = PV(C_COMP_THR);
    s->comp_ratio       = PV(C_COMP_RATIO);
    s->comp_attack_ms   = PV(C_COMP_ATT);
    s->comp_release_ms  = PV(C_COMP_REL);
    s->comp_release_tail_ms = PV(C_COMP_REL_TAIL);
    s->comp_makeup_db   = PV(C_COMP_MAKEUP);
    s->comp_knee_db     = PV(C_COMP_KNEE);
    s->gate_thresh_db   = PV(C_GATE_THR);
    s->gate_ratio       = PV(C_GATE_RATIO);
    s->gate_floor_db    = PV(C_GATE_FLOOR);
    s->lim_ceiling_db    = PV(C_LIM_CEIL);
    s->lim_lookahead_ms  = SF_LIM_LOOK;
    s->lim_release_ms    = SF_LIM_REL;
    s->bypass            = PV(C_BYPASS) > 0.5f;
   #undef PV
    if (s->comp_ratio < 1.0f) s->comp_ratio = 1.0f;
    if (s->comp_knee_db < 0.1f) s->comp_knee_db = 0.1f;
    if (s->comp_release_tail_ms < 0.0f) s->comp_release_tail_ms = 0.0f;
    if (s->deess_max_db < 0.0f) s->deess_max_db = 0.0f;
    sf_apply(s);
}

/* ---- LADSPA entry points ---- */
static LADSPA_Handle sf_instantiate(const LADSPA_Descriptor *d, unsigned long sr)
{
    Plugin *p = (Plugin *)calloc(1, sizeof(Plugin));
    if (!p) return NULL;
    p->ch = (int)(long)d->ImplementationData;
    p->fs = sr ? sr : 48000;
    p->tmp = (float *)calloc((size_t)SF_CHUNK * 2, sizeof(float));
    if (!p->tmp) { free(p); return NULL; }
    if (sf_init(&p->dsp, (int)p->fs, p->ch) != 0) { free(p->tmp); free(p); return NULL; }
    p->meter_path = meter_path_for(p->ch);
    attach_meter(p);
    p->shared_path = shared_path_new(p->ch);
    attach_shared(p);
    p->ready = 0;
    return (LADSPA_Handle)p;
}

static void sf_connect_port(LADSPA_Handle h, unsigned long port, LADSPA_Data *loc)
{
    Plugin *p = (Plugin *)h;
    if (p && port < 64) p->port[port] = loc;
}

/* Pick up a live parameter block written since the last block was processed.
 * Returns 1 when new values were taken, 0 when nothing changed (or the writer
 * was mid-update / the read was torn -- the next block retries). */
static int read_live(Plugin *p)
{
    if (!p->shared) return 0;
    const unsigned s = __atomic_load_n(&p->shared->seq, __ATOMIC_ACQUIRE);
    if (s == p->last_shared_seq) return 0;
    SfParamBlock b;
    if (!sf_shared_read_params(p->shared, &b)) return 0;
    if (__atomic_load_n(&p->shared->seq, __ATOMIC_ACQUIRE) != s) return 0;
    p->last_shared_seq = s;
    for (int i = 0; i < SF_PARAM_COUNT; i++) {
        float v = b.v[i];
        const CtrlDef *c = &kCtrl[i];
        if (!isfinite(v)) v = c->def;
        if ((c->hint & LADSPA_HINT_BOUNDED_BELOW) && v < c->lo) v = c->lo;
        if ((c->hint & LADSPA_HINT_BOUNDED_ABOVE) && v > c->hi) v = c->hi;
        p->live[i] = v;
    }
    p->have_live = 1;
    return 1;
}

/* Control caches: apply_params() redesigns every biquad, so the run callback
 * compares the effective values against the last ones it applied and skips the
 * redesign when nothing changed. Returns 1 when the DSP was re-applied. */
static int sync_params(Plugin *p)
{
    const int live_changed = read_live(p);
    if (!p->last_valid) {
        apply_params(p);
        for (int i = 0; i < C_COUNT; i++) p->last[i] = param_value(p, i);
        p->last_valid = 1;
        p->ready = 1;
        return 1;
    }
    int changed = live_changed;
    if (!changed) {
        for (int i = 0; i < C_COUNT; i++) {
            if (param_value(p, i) != p->last[i]) { changed = 1; break; }
        }
    }
    if (changed) {
        apply_params(p);
        for (int i = 0; i < C_COUNT; i++) p->last[i] = param_value(p, i);
    }
    p->ready = 1;
    return changed;
}

static void sf_activate_cb(LADSPA_Handle h)
{
    Plugin *p = (Plugin *)h;
    if (!p) return;
    const int ch = p->ch;
    /* Close the meter first: sf_init() clears the state, and with it the only
     * pointer to the mapping. */
    sf_meter_close(&p->dsp);
    sf_free(&p->dsp);
    sf_init(&p->dsp, (int)p->fs, ch);
    p->dsp.gate_gain = 1.0f;
    p->dsp.lim_gain = 1.0f;
    attach_meter(p);
    p->last_valid = 0;
    /* The shared mapping and the live state survive a re-activate on purpose:
     * PipeWire suspends an idle filter-chain node and calls activate() again
     * when audio resumes. Resetting the baseline here would silently drop the
     * live parameters back to the static control ports on the next play. */
    if (!p->shared) attach_shared(p);
    /* The host has set its control ports by now: read them and publish, so the
     * parameters a chain is running can be checked before any audio flows. */
    sync_params(p);
    sf_meter_publish_params(&p->dsp);
}

static void sf_run_cb(LADSPA_Handle h, unsigned long n)
{
    Plugin *p = (Plugin *)h;
    if (!p || !n) return;

    const int ch = p->ch;
    const unsigned base = (unsigned)ch * 2u; /* audio in + out */

    /* audio ports are ports 0..2*ch-1 */
    LADSPA_Data *in[2] = { NULL, NULL };
    LADSPA_Data *out[2] = { NULL, NULL };
    for (int c = 0; c < ch; c++) {
        in[c]  = p->port[c];
        out[c] = p->port[ch + c];
        if (!in[c] || !out[c]) return;
    }
    (void)base;

    /* The host passes the real graph rate to instantiate(); there is no rate
     * port, so a host cannot change the DSP rate behind the plugin's back. */

    if (sync_params(p) && p->dsp.meter)
        sf_meter_publish_params(&p->dsp);

    unsigned long done = 0;
    while (done < n) {
        unsigned long m = n - done;
        if (m > SF_CHUNK) m = SF_CHUNK;
        if (p->dsp.bypass) {
            for (unsigned long i = 0; i < m; i++)
                for (int c = 0; c < ch; c++) {
                    float v = in[c][done + i];
                    out[c][done + i] = isfinite(v) ? v : 0.0f;
                }
            sf_meter_bypass(&p->dsp, 1);
            done += m;
            continue;
        }
        for (unsigned long i = 0; i < m; i++) {
            for (int c = 0; c < ch; c++) {
                float v = in[c][done + i];
                if (!isfinite(v)) v = 0.0f;
                p->tmp[i * ch + c] = v;
            }
        }
        sf_process(&p->dsp, p->tmp, (int)m);
        for (unsigned long i = 0; i < m; i++)
            for (int c = 0; c < ch; c++)
                out[c][done + i] = p->tmp[i * ch + c];
        done += m;
    }
}

static void sf_cleanup_cb(LADSPA_Handle h)
{
    Plugin *p = (Plugin *)h;
    if (!p) return;
    /* Unmap before the state goes: the mapping outlives the state otherwise, and
     * the file would keep a stale "active" flag for the GUI to read. */
    sf_meter_close(&p->dsp);
    if (p->shared) sf_shared_close(p->shared);
    sf_free(&p->dsp);
    free(p->shared_path);
    free(p->meter_path);
    free(p->tmp);
    free(p);
}

/* ---- descriptors ---- */
typedef struct {
    LADSPA_Descriptor      desc;
    LADSPA_PortDescriptor  pdesc[3 + 2 + C_COUNT];
    const char            *pname[3 + 2 + C_COUNT];
    LADSPA_PortRangeHint   phint[3 + 2 + C_COUNT];
    int                    built;
} Class;

#define CLASS_STEREO 0
#define CLASS_MONO   1

static Class g_class[2];

static Class *build_class(int which)
{
    Class *k = &g_class[which];
    const int ch = (which == CLASS_MONO) ? 1 : 2;
    if (g_class[0].built && g_class[1].built) return k;
    if (k->built) return k;

    memset(k, 0, sizeof(*k));
    unsigned np = 0;

    static const char *audio_names[2][2] = {
        { "Input L", "Input R" },
        { "Output L", "Output R" },
    };
    static const char *mono_names[2] = { "Input", "Output" };

    for (int c = 0; c < ch; c++) {
        k->pdesc[np] = LADSPA_PORT_INPUT | LADSPA_PORT_AUDIO;
        k->pname[np] = (ch == 1) ? mono_names[0] : audio_names[0][c];
        k->phint[np].HintDescriptor = 0;
        k->phint[np].LowerBound = 0; k->phint[np].UpperBound = 0;
        np++;
    }
    for (int c = 0; c < ch; c++) {
        k->pdesc[np] = LADSPA_PORT_OUTPUT | LADSPA_PORT_AUDIO;
        k->pname[np] = (ch == 1) ? mono_names[1] : audio_names[1][c];
        k->phint[np].HintDescriptor = 0;
        k->phint[np].LowerBound = 0; k->phint[np].UpperBound = 0;
        np++;
    }
    for (int i = 0; i < C_COUNT; i++) {
        k->pdesc[np] = LADSPA_PORT_INPUT | LADSPA_PORT_CONTROL;
        k->pname[np] = kCtrl[i].name;
        k->phint[np].HintDescriptor = kCtrl[i].hint;
        k->phint[np].LowerBound = kCtrl[i].lo;
        k->phint[np].UpperBound = kCtrl[i].hi;
        np++;
    }

    k->desc.UniqueID     = (which == CLASS_MONO) ? 19002u : 19001u;
    k->desc.Label        = (which == CLASS_MONO) ? "speechfit_mono" : "speechfit_stereo";
    k->desc.Properties   = LADSPA_PROPERTY_HARD_RT_CAPABLE;
    k->desc.Name         = (which == CLASS_MONO) ? "SpeechFit speech enhancer (mono)"
                                                 : "SpeechFit speech enhancer (stereo)";
    k->desc.Maker        = "Huru";
    k->desc.Copyright    = "none";
    k->desc.PortCount    = (LADSPA_PortCount)np;
    k->desc.PortDescriptors = k->pdesc;
    k->desc.PortNames       = k->pname;
    k->desc.PortRangeHints  = k->phint;
    k->desc.ImplementationData = (void *)(long)ch;
    k->desc.instantiate     = sf_instantiate;
    k->desc.connect_port    = sf_connect_port;
    k->desc.activate        = sf_activate_cb;
    k->desc.run             = sf_run_cb;
    k->desc.run_adding      = NULL;
    k->desc.set_run_adding_gain = NULL;
    k->desc.deactivate      = NULL;
    k->desc.cleanup         = sf_cleanup_cb;
    k->built = 1;
    return k;
}

const LADSPA_Descriptor *ladspa_descriptor(unsigned long index)
{
    build_class(CLASS_STEREO);
    build_class(CLASS_MONO);
    if (index == 0) return &g_class[CLASS_STEREO].desc;
    if (index == 1) return &g_class[CLASS_MONO].desc;
    return NULL;
}
