/* tools/meter_read.c - print what a running chain published.
 *
 * The window reads the same file; this is for a terminal, a script (bin/chain-check)
 * and for looking at a live chain without starting the GUI.
 *
 *   meter_read FILE            the parameters the plugin is running, one line
 *   meter_read FILE --all      everything: levels, gains, parameters
 *
 * FILE defaults to $XDG_RUNTIME_DIR/speechfit-meter-sink.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/speechfit_dsp.h"

static const char *kParamName[SF_METER_PARAMS] = {
    "highpass_hz",  "mid_cut_db",    "presence_hz",  "presence_db",
    "clarity_db",   "deess_max_db",  "deess_thresh", "comp_thresh",
    "comp_ratio",   "comp_attack",   "comp_release", "comp_rel_tail",
    "comp_makeup",  "comp_knee",     "gate_thresh",  "gate_ratio",
    "gate_range",   "limiter_ceiling"
};

int main(int argc, char **argv)
{
    const char *path = NULL;
    int all = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) all = 1;
        else path = argv[i];
    }

    char fallback[512];
    if (!path) {
        const char *runtime = getenv("XDG_RUNTIME_DIR");
        if (!runtime || !*runtime) {
            fprintf(stderr, "meter_read: no FILE and no XDG_RUNTIME_DIR\n");
            return 2;
        }
        snprintf(fallback, sizeof(fallback), "%s/speechfit-meter-sink", runtime);
        path = fallback;
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "meter_read: cannot open %s (no chain has published there)\n", path);
        return 1;
    }
    SfMeter m;
    const size_t got = fread(&m, 1, sizeof(m), f);
    fclose(f);
    if (got != sizeof(m) || m.magic != SF_METER_MAGIC) {
        fprintf(stderr, "meter_read: %s is not a speechfit meter (magic %08x, %zu bytes)\n",
                path, m.magic, got);
        return 1;
    }

    if (!all) {
        /* One line, %g, in control-port order: what a script compares against the
         * config it installed. */
        for (int i = 0; i < SF_METER_PARAMS; i++)
            printf("%g%c", (double)m.applied[i], i + 1 < SF_METER_PARAMS ? ' ' : '\n');
        return 0;
    }

    printf("file        %s\n", path);
    printf("active      %d   bypassed %d   seq %u   %d ch @ %d Hz   %s\n",
           m.active, m.bypassed, m.seq, m.ch, m.fs,
           m.seq == 0 ? "(never published)" : "");
    printf("in          peak %7.2f  rms %7.2f dBFS\n", (double)m.in_peak_db, (double)m.in_rms_db);
    printf("out         peak %7.2f  rms %7.2f dBFS\n", (double)m.out_peak_db, (double)m.out_rms_db);
    printf("gate        avg %+7.2f  peak %+7.2f dB\n", (double)m.gate_avg_db, (double)m.gate_peak_db);
    printf("de-ess      avg %+7.2f  peak %+7.2f dB\n", (double)m.deess_avg_db, (double)m.deess_peak_db);
    printf("compressor  avg %+7.2f  peak %+7.2f dB   (makeup %+.1f, threshold %+.1f)\n",
           (double)m.comp_avg_db, (double)m.comp_peak_db, (double)m.comp_makeup_db,
           (double)m.comp_thresh_db);
    printf("limiter     avg %+7.2f  peak %+7.2f dB   (ceiling %+.1f)\n", (double)m.lim_avg_db,
           (double)m.lim_peak_db, (double)m.lim_ceiling_db);
    printf("gate thr    %+.1f dB\n", (double)m.gate_thresh_db);
    printf("parameters the plugin is running:\n");
    for (int i = 0; i < SF_METER_PARAMS; i++)
        printf("  %-16s %g\n", kParamName[i], (double)m.applied[i]);
    return 0;
}
