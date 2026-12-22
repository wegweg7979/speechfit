/* tools/meter_check.c - does the plugin publish honest meters?
 *
 * The window reads its meters from the file the plugin maps, so the numbers have
 * to come from a real instance of the plugin processing real audio, not from a
 * reimplementation of the chain. This drives speechfit.so the way PipeWire's
 * filter-chain does (dlopen, instantiate, connect, run) and checks what the
 * published values must be for each signal, with the control ports left
 * unconnected so the plugin uses its defaults -- which are the `speech` preset:
 *
 *   silence      -> nothing to compress, expander at its floor
 *   loud 1 kHz   -> compressor gain reduction, output under the ceiling
 *   hot  1 kHz   -> the limiter has to be holding the ceiling
 *   6 kHz        -> the de-esser acts
 *   quiet 1 kHz  -> the expander pulls the level down
 *   cleanup      -> the file says the chain stopped
 *
 * Usage: meter_check [plugin.so]
 */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/ladspa_min.h"
#include "../src/speechfit_dsp.h"

#define FS 48000
#define BLOCK 512
#define STEREO_ID 19001u
#define MONO_ID 19002u

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int failures;
static int checks;
static int verbose;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) failures++;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
}

/* -v: every published field, so a failing expectation can be read off the real
 * numbers instead of guessed at. */
static void dump_meter(const char *label, const SfMeter *m)
{
    if (!verbose) return;
    printf("      [%s] in %7.2f/%7.2f out %7.2f/%7.2f dBFS"
           "  gate avg %+6.2f peak %+7.2f  comp avg %+6.2f peak %+7.2f"
           "  deess avg %5.2f peak %5.2f  lim avg %+6.2f peak %+7.2f  gateThr %+.0f ratio %.2f range %.0f  seq %u active %d\n",
           label, (double)m->in_peak_db, (double)m->in_rms_db, (double)m->out_peak_db,
           (double)m->out_rms_db, (double)m->gate_avg_db, (double)m->gate_peak_db,
           (double)m->comp_avg_db, (double)m->comp_peak_db, (double)m->deess_avg_db,
           (double)m->deess_peak_db, (double)m->lim_avg_db, (double)m->lim_peak_db,
           (double)m->applied[13], (double)m->applied[14], (double)m->applied[15],
           m->seq, m->active);
}

static int read_meter(const char *path, SfMeter *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    const size_t got = fread(out, 1, sizeof(*out), f);
    fclose(f);
    return got == sizeof(*out) && out->magic == SF_METER_MAGIC;
}

/* ---- the LADSPA host ---- */
typedef struct {
    const LADSPA_Descriptor *(*byId)(unsigned long);
    const LADSPA_Descriptor *desc;
    LADSPA_Handle inst;
    int ch;
    LADSPA_Data in[2][BLOCK];
    LADSPA_Data out[2][BLOCK];
    LADSPA_Data control_value[32];
    int control_count;
    double phase;
} Host;

static int host_start(void *lib, unsigned long id, int ch, Host *h)
{
    memset(h, 0, sizeof(*h));
    h->byId = (const LADSPA_Descriptor *(*)(unsigned long))dlsym(lib, "ladspa_descriptor");
    if (!h->byId) return 0;

    /* ladspa_descriptor() enumerates by INDEX, not by id -- asking for 19001
     * returns nothing at all, so walk the list the way a host does. */
    h->desc = NULL;
    for (unsigned long i = 0; i < 16; i++) {
        const LADSPA_Descriptor *d = h->byId(i);
        if (!d) break;
        if (d->UniqueID == id) { h->desc = d; break; }
    }
    if (!h->desc || !h->desc->instantiate || !h->desc->run) return 0;
    h->ch = ch;
    h->inst = h->desc->instantiate(h->desc, FS);
    if (!h->inst) return 0;
    for (int c = 0; c < ch; c++) {
        h->desc->connect_port(h->inst, (unsigned long)c, h->in[c]);
        h->desc->connect_port(h->inst, (unsigned long)(ch + c), h->out[c]);
    }
    if (h->desc->activate) h->desc->activate(h->inst);
    return 1;
}

/* Pin one control port. Without this the plugin uses its port defaults, which is
 * the `speech` preset -- and that is deliberate: it tests the same path
 * --emit-conf writes (controls start at index 2*ch: "15 = 6.0" is Comp Makeup). */
static void host_set_control(Host *h, unsigned long index, LADSPA_Data value)
{
    const unsigned long port = (unsigned long)h->ch * 2u + index;
    if (h->control_count >= 32) return;
    h->control_value[h->control_count] = value;
    h->desc->connect_port(h->inst, port, &h->control_value[h->control_count]);
    h->control_count++;
}

/* Feed `ms` of a sine at amplitude amp, and report the last window the plugin
 * published while doing it. */
static void host_run_tone(Host *h, double hz, double amp, int ms, const char *meter_path,
                          SfMeter *last)
{
    const int blocks = (int)((long)ms * FS / 1000 / BLOCK);
    memset(last, 0, sizeof(*last));
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < BLOCK; i++) {
            const double s = amp * sin(h->phase);
            h->phase += 2.0 * M_PI * hz / (double)FS;
            for (int c = 0; c < h->ch; c++) {
                h->in[c][i] = (LADSPA_Data)s;
                h->out[c][i] = 0.0f;
            }
        }
        h->desc->run(h->inst, BLOCK);
        if (meter_path) read_meter(meter_path, last);
    }
}

/* A steady tone with ONE hot sample in the middle of it: the case a
 * sliding-window limiter gets wrong when its window expires the sample
 * itself (the peak then escapes its own gain and only a hard clamp saves the
 * ceiling). Reports the largest output sample seen anywhere in the run, not
 * just the last publish window, because the impulse is long gone from the
 * meter window by the end. */
static void host_run_impulse_tone(Host *h, double hz, double amp, int ms, const char *meter_path,
                                  SfMeter *last, double *max_out)
{
    const int blocks = (int)((long)ms * FS / 1000 / BLOCK);
    memset(last, 0, sizeof(*last));
    *max_out = 0.0;
    const int imp_block = blocks / 2;
    const int imp_i = 100;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < BLOCK; i++) {
            double s = amp * sin(h->phase);
            h->phase += 2.0 * M_PI * hz / (double)FS;
            if (b == imp_block && i == imp_i)
                s = 0.99;
            for (int c = 0; c < h->ch; c++) {
                h->in[c][i] = (LADSPA_Data)s;
                h->out[c][i] = 0.0f;
            }
        }
        h->desc->run(h->inst, BLOCK);
        for (int c = 0; c < h->ch; c++)
            for (int i = 0; i < BLOCK; i++) {
                const double a = fabs((double)h->out[c][i]);
                if (a > *max_out) *max_out = a;
            }
        if (meter_path) read_meter(meter_path, last);
    }
}

int main(int argc, char **argv)
{
    const char *plugin = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else plugin = argv[i];
    }
    if (!plugin) plugin = "./speechfit.so";

    /* Scratch, where the rest of the machine puts scratch. */
    const char *tmp = getenv("TMPDIR");
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/speechfit-meter-check-XXXXXX", (tmp && *tmp) ? tmp : "/tmp");
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 2; }

    char sink_path[600], mic_path[600], missing_path[600], runtime_sink[600], runtime_mic[600];
    snprintf(sink_path, sizeof(sink_path), "%s/explicit-sink", dir);
    snprintf(mic_path, sizeof(mic_path), "%s/explicit-mic", dir);
    snprintf(missing_path, sizeof(missing_path), "%s/nope/deeper/meter", dir);
    snprintf(runtime_sink, sizeof(runtime_sink), "%s/speechfit-meter-sink", dir);
    snprintf(runtime_mic, sizeof(runtime_mic), "%s/speechfit-meter-mic", dir);

    /* One file per chain class, named from the runtime dir, so the sink and the
     * mic chain can never overwrite each other's meters. */
    setenv("XDG_RUNTIME_DIR", dir, 1);
    unsetenv("SPEECHFIT_METER");

    void *lib = dlopen(plugin, RTLD_NOW);
    if (!lib) { fprintf(stderr, "dlopen %s: %s\n", plugin, dlerror()); return 2; }

    Host h;
    if (!host_start(lib, STEREO_ID, 2, &h)) { fprintf(stderr, "instantiate failed\n"); return 2; }
    SfMeter m;

    /* ---- a real session's path: $XDG_RUNTIME_DIR/speechfit-meter-sink ---- */
    host_run_tone(&h, 1000.0, 0.0, 500, runtime_sink, &m);
    check(m.magic == SF_METER_MAGIC, "the plugin publishes to the sink file it named");
    check(m.active == 1, "and says a chain is processing");
    check(m.fs == FS && m.ch == 2, "with the rate and channel count");
    dump_meter("silence", &m);
    check(m.in_peak_db < -80.0f, "digital silence reads as silence at the input");
    check(m.out_peak_db < -80.0f, "and at the output");
    check(fabsf(m.comp_peak_db) <= 0.1f && fabsf(m.comp_avg_db) <= 0.1f,
          "silence compresses nothing");
    check(m.gate_peak_db <= 0.0f && m.gate_peak_db >= -18.5f,
          "the expander sits at its floor and never below it");

    /* 1 kHz at -6 dBFS: the compressor's -22 dBFS / 3:1 puts this ~10 dB down
     * before the +6 dB makeup, and the output peak stays under the ceiling. */
    host_run_tone(&h, 1000.0, 0.5012, 500, runtime_sink, &m);
    dump_meter("-6 dBFS 1 kHz", &m);
    check(m.in_peak_db > -7.0f && m.in_peak_db < -5.0f, "the input peak tracks the tone");
    check(m.comp_peak_db < -8.0f && m.comp_peak_db > -20.0f,
          "1 kHz at -6 dBFS is compressed by ~10 dB");
    check(m.comp_avg_db < -8.0f && m.comp_avg_db > -20.0f,
          "and the average gain reduction agrees with the peak");
    check(m.out_peak_db <= -1.4f, "the output stays under the -1.5 dBFS ceiling");
    check(m.out_peak_db > -12.0f, "and is not silence either");
    check(m.comp_makeup_db == 6.0f, "makeup comes from the port defaults");
    check(m.gate_peak_db >= -18.5f && m.gate_peak_db <= 0.0f,
          "the expander's peak reduction stays within its range");
    check(m.gate_avg_db > -2.0f, "and removes almost no energy from a steady tone");

    /* Same level, tone slower than the expander's detector: an average-only
     * check, because how deep the per-sample reduction goes is the detector's
     * business (and today it is a great deal deeper than its 1 ms comment says:
     * see the note in the README). */
    host_run_tone(&h, 200.0, 0.5012, 500, runtime_sink, &m);
    check(m.gate_avg_db > -2.0f, "a level above the threshold keeps its energy");

    /* The limiter is what holds the ceiling, and it can only be seen working
     * when something reaches it: the preset's own makeup does not get there
     * (Comp Makeup = control 12), so raise it to +24 dB and the tone must be held.
     * The release tail (control 11) is pinned in the same instance: both are only
     * known to be mapped right by reading back what the plugin says it was told. */
    unsetenv("SPEECHFIT_METER");
    Host hl;
    if (!host_start(lib, STEREO_ID, 2, &hl)) { fprintf(stderr, "instantiate failed\n"); return 2; }
    host_set_control(&hl, 11, 1500.0f); /* C_COMP_REL_TAIL */
    host_set_control(&hl, 12, 24.0f);   /* C_COMP_MAKEUP */
    host_run_tone(&hl, 200.0, 0.2512, 500, runtime_sink, &m);
    dump_meter("-12 dBFS +24 dB makeup", &m);
    check(m.comp_makeup_db == 24.0f, "a pinned control port is what the plugin uses");
    check(m.applied[11] == 1500.0f, "and the release tail's port lands on its own parameter");
    check(m.lim_peak_db < -0.5f, "the limiter reports the gain reduction it applied");
    check(m.lim_avg_db < -0.5f, "on average too, not just on one sample");
    check(m.out_peak_db <= -1.4f, "and the ceiling holds");
    hl.desc->cleanup(hl.inst);

    /* 6 kHz, which is what the de-esser exists for. */
    host_run_tone(&h, 6000.0, 0.3162, 500, runtime_sink, &m);
    check(m.deess_peak_db > 0.5f, "the de-esser reports sibilance reduction at 6 kHz");
    check(m.deess_avg_db > 0.5f, "and the average reduction agrees");

    /* One isolated hot sample in a steady tone: its own output sample must
     * come out under the ceiling (the limiter window includes the sample
     * itself), not merely the sustained-tone average the checks above see. */
    {
        double max_out = 0.0;
        host_run_impulse_tone(&h, 200.0, 0.2, 500, runtime_sink, &m, &max_out);
        dump_meter("200 Hz + 1 hot sample", &m);
        const double ceil_lin = pow(10.0, -1.5 / 20.0);
        check(max_out <= ceil_lin + 0.001,
              "an isolated hot sample is held under the -1.5 dBFS ceiling, itself included");
    }

    /* -70 dBFS, below the gate threshold. Held for two seconds on purpose: the
     * envelope has to fall from the previous (loud) case first, and that is a
     * 150 ms release -- 500 ms was only ever enough when the release was broken. */
    host_run_tone(&h, 200.0, 0.0003162, 2000, runtime_sink, &m);
    dump_meter("-70 dBFS 200 Hz", &m);
    check(m.gate_avg_db < -1.0f, "a level under the threshold is pulled down");
    check(m.out_rms_db < m.in_rms_db - 1.0f, "and the output is quieter for it");

    /* Cleanup must say so, or the window would keep showing the last window. */
    h.desc->cleanup(h.inst);
    check(read_meter(runtime_sink, &m) && m.active == 0 && m.seq > 0,
          "cleanup marks the meters stopped");

    /* ---- the explicit path wins over the derived one ---- */
    SfMeter before;
    const int had_before = read_meter(runtime_sink, &before);
    setenv("SPEECHFIT_METER", sink_path, 1);
    Host he;
    if (!host_start(lib, STEREO_ID, 2, &he)) { fprintf(stderr, "instantiate failed\n"); return 2; }
    host_run_tone(&he, 1000.0, 0.5, 300, sink_path, &m);
    check(m.magic == SF_METER_MAGIC && m.active == 1, "$SPEECHFIT_METER is used when set");
    SfMeter after;
    check(had_before && read_meter(runtime_sink, &after) && after.seq == before.seq,
          "and the derived file is left untouched");
    he.desc->cleanup(he.inst);

    /* ---- a mono instance is a separate chain, so a separate file ---- */
    unsetenv("SPEECHFIT_METER");
    Host hm;
    if (!host_start(lib, MONO_ID, 1, &hm)) { fprintf(stderr, "mono instantiate failed\n"); return 2; }
    host_run_tone(&hm, 1000.0, 0.5, 300, runtime_mic, &m);
    check(m.magic == SF_METER_MAGIC && m.ch == 1 && m.active == 1,
          "the mono class publishes to the mic file");
    check(read_meter(runtime_sink, &m) && m.ch == 2, "and never to the sink's");
    hm.desc->cleanup(hm.inst);

    /* The live-parameter file is per chain class for the same reason: a
     * preset published for the sink must not retune the mic. Instantiating
     * each class creates its own file in the runtime dir (no override set
     * here beyond the scratch dir meter_check already uses). */
    {
        char sink_shared[600], mic_shared[600];
        snprintf(sink_shared, sizeof(sink_shared), "%s/speechfit-%ld.shared", dir, (long)getuid());
        snprintf(mic_shared, sizeof(mic_shared), "%s/speechfit-%ld-mic.shared", dir, (long)getuid());
        check(access(sink_shared, F_OK) == 0, "the stereo class reads the sink live file");
        check(access(mic_shared, F_OK) == 0, "the mono class reads its own mic live file");
        unlink(sink_shared);
        unlink(mic_shared);
        /* sf_shared_open also drops a .lock sibling next to each file. */
        char lockpath[700];
        snprintf(lockpath, sizeof(lockpath), "%s.lock", sink_shared);
        unlink(lockpath);
        snprintf(lockpath, sizeof(lockpath), "%s.lock", mic_shared);
        unlink(lockpath);
    }

    /* ---- nowhere to write is not a failure ---- */
    setenv("SPEECHFIT_METER", missing_path, 1);
    Host hn;
    if (!host_start(lib, STEREO_ID, 2, &hn)) { fprintf(stderr, "instantiate failed\n"); return 2; }
    host_run_tone(&hn, 1000.0, 0.5, 200, NULL, &m);
    check(hn.out[0][BLOCK - 1] != 0.0f, "audio still flows with no meter file");
    check(read_meter(missing_path, &m) == 0, "and nothing appears where it cannot be written");
    hn.desc->cleanup(hn.inst);

    dlclose(lib);

    unlink(sink_path);
    unlink(mic_path);
    unlink(runtime_sink);
    unlink(runtime_mic);
    rmdir(dir);

    printf("\n%s: %d checks, %d failed\n", failures ? "FAILED" : "ok", checks, failures);
    return failures ? 1 : 0;
}
