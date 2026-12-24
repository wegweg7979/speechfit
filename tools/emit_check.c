/* tools/emit_check.c - are the numbers in the config the preset's numbers?
 *
 * The chain can be wired perfectly and still run the wrong values: the plugin runs
 * to spec on whatever it is handed, and what it is handed comes from the config
 * this repository generates. That is one code path with no second opinion, so this
 * tool is the second opinion: it generates the config for every preset and both
 * media, then compares every control with the preset table it came from.
 *
 * It needs no PipeWire at all, which is the point -- bin/chain-check covers the
 * host side (that control N is the port the config thinks it is), this covers the
 * values, and neither can see the other's half.
 *
 *   make tools/emit_check && ./tools/emit_check
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/speechfit_emit.h"
#include "../src/speechfit_presets.h"

#define X(name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, \
          att, rel, rel_tail, makeup, knee, gate_thr, gate_ratio, gate_range, ceil)       \
    { name, desc, hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thr, thr, ratio, att, \
      rel, rel_tail, makeup, knee, gate_thr, gate_ratio, gate_range, ceil },
static const Preset kPresets[] = { SF_PRESETS(X) };
#undef X
static const int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));

/* How many controls the config is expected to write. */
#define CONTROLS 18

static int checks = 0;
static int failed = 0;

static void check(int ok, const char *what)
{
    checks++;
    if (ok) {
        printf("PASS  %s\n", what);
    } else {
        failed++;
        printf("FAIL  %s\n", what);
    }
}

/* The control index -> preset field mapping, with the tolerance each field's
 * printed precision allows (the emitter writes 0, 1 or 2 decimals). */
typedef struct {
    double value;
    double tolerance;
    const char *name;
} Expect;

static int expected_controls(const Preset *p, Expect *out)
{
    out[0] = (Expect){p->hpf_hz, 0.005, "highpass Hz"};
    out[1] = (Expect){p->mud_db, 0.005, "mid cut dB"};
    out[2] = (Expect){p->pres_hz, 0.5, "presence Hz"};
    out[3] = (Expect){p->pres_db, 0.005, "presence dB"};
    out[4] = (Expect){p->clar_db, 0.005, "clarity dB"};
    out[5] = (Expect){p->deess_max_db, 0.005, "de-ess amount dB"};
    out[6] = (Expect){p->deess_thresh_db, 0.05, "de-ess threshold dB"};
    out[7] = (Expect){p->comp_thresh_db, 0.05, "comp threshold dB"};
    out[8] = (Expect){p->comp_ratio, 0.005, "comp ratio"};
    out[9] = (Expect){p->comp_attack_ms, 0.05, "comp attack ms"};
    out[10] = (Expect){p->comp_release_ms, 0.5, "comp release ms"};
    out[11] = (Expect){p->comp_release_tail_ms, 0.5, "comp release tail ms"};
    out[12] = (Expect){p->comp_makeup_db, 0.05, "comp makeup dB"};
    out[13] = (Expect){p->comp_knee_db, 0.05, "comp knee dB"};
    out[14] = (Expect){p->gate_thresh_db, 0.5, "gate threshold dB"};
    out[15] = (Expect){p->gate_ratio, 0.005, "gate ratio"};
    out[16] = (Expect){p->gate_floor_db, 0.5, "gate range dB"};
    out[17] = (Expect){p->lim_ceiling_db, 0.05, "limiter ceiling dB"};
    return CONTROLS;
}

/* The config for one (media, input) pair as a heap string. */
static char *emit(const char *media, const Preset *p, const char *target, const char *input)
{
    char *text = NULL;
    size_t size = 0;
    FILE *stream = open_memstream(&text, &size);
    if (!stream) {
        fprintf(stderr, "emit_check: open_memstream failed\n");
        exit(1);
    }
    sf_emit_conf(stream, media, p, "/path/to/speechfit.so", target, input);
    fclose(stream);
    return text;
}

int main(void)
{
    for (int pi = 0; pi < kPresetCount; pi++) {
        const Preset *p = &kPresets[pi];
        for (int mi = 0; mi < 2; mi++) {
            const char *media = mi == 0 ? "sink" : "mic";
            const char *label = mi == 0 ? "speechfit_stereo" : "speechfit_mono";

            char *text = NULL;
            size_t size = 0;
            FILE *stream = open_memstream(&text, &size);
            if (!stream) {
                fprintf(stderr, "emit_check: open_memstream failed\n");
                return 1;
            }
            sf_emit_conf(stream, media, p, "/path/to/speechfit.so", "some.sink", NULL);
            fclose(stream);

            printf("preset %s (%s)\n", p->name, media);
            char what[256];
            snprintf(what, sizeof(what), "  %s (%s): one node with the %s label", p->name, media,
                     label);
            check(text && strstr(text, label) != NULL, what);

            const char *block = text ? strstr(text, "control = {") : NULL;
            if (!block) {
                check(0, "  the config writes a control block");
                free(text);
                continue;
            }

            Expect want[CONTROLS];
            const int count = expected_controls(p, want);
            double got[CONTROLS];
            int have[CONTROLS];
            for (int i = 0; i < CONTROLS; i++)
                have[i] = 0;

            const char *q = block + strlen("control = {");
            int index = 0;
            double value = 0.0;
            int consumed = 0;
            int pairs = 0;
            while (sscanf(q, " %d = %lf%n", &index, &value, &consumed) == 2) {
                q += consumed;
                pairs++;
                if (index >= 0 && index < CONTROLS) {
                    got[index] = value;
                    have[index] = 1;
                }
            }

            snprintf(what, sizeof(what), "  %s (%s): all %d controls written (%d found)", p->name,
                     media, count, pairs);
            check(pairs == count, what);

            int wrong = 0;
            for (int i = 0; i < count; i++) {
                if (!have[i]) {
                    printf("        control %d (%s) missing\n", i, want[i].name);
                    wrong++;
                    continue;
                }
                if (fabs(got[i] - want[i].value) > want[i].tolerance) {
                    printf("        control %d (%s) is %.3f, the %s preset says %.3f\n", i,
                           want[i].name, got[i], p->name, want[i].value);
                    wrong++;
                }
            }
            snprintf(what, sizeof(what), "  %s (%s): every value is the preset's", p->name, media);
            check(wrong == 0, what);

            /* The chain has to be attached to something, or it feeds itself (see the
             * README): a config with no node.target is a loop waiting to happen. */
            snprintf(what, sizeof(what), "  %s (%s): attached to the sink it was given", p->name,
                     media);
            check(strstr(text, "some.sink") != NULL, what);

            free(text);
        }
    }

    /* ---- input selection: a source target, and a sink monitor as a tap ----
     * A ".monitor" name only exists inside pipewire-pulse: the native graph
     * has no such node, so the capture must ask for the sink's monitor ports
     * (stream.capture.sink) with the sink itself as target.object. */
    {
        const Preset *p = &kPresets[0];
        char *src = emit("sink", p, "hw.sink", "alsa_input.testmic");
        check(strstr(src, "target.object    = \"alsa_input.testmic\"") != NULL,
              "a source input becomes the capture's target.object");
        check(strstr(src, "stream.capture.sink") == NULL && strstr(src, "\"speechfit.sink\"") == NULL,
              "a source input presents no virtual sink and sets no tap flag");
        free(src);

        char *mon = emit("sink", p, "hw.sink", "alsa_output.test-speakers.monitor");
        check(strstr(mon, "stream.capture.sink = true") != NULL &&
              strstr(mon, "target.object    = \"alsa_output.test-speakers\"") != NULL &&
              strstr(mon, "target.object    = \"alsa_output.test-speakers.monitor\"") == NULL,
              "a .monitor input becomes a native sink tap (no suffix, stream.capture.sink)");
        free(mon);

        /* The suffix is stripped on the raw name, so a name that needs escaping
         * must stay escaped in what is left. */
        char *esc = emit("sink", p, "hw.sink", "we\"ird.monitor");
        check(strstr(esc, "stream.capture.sink = true") != NULL &&
              strstr(esc, "target.object    = \"we\\\"ird\"") != NULL,
              "a monitor name is escaped and shortened together");
        free(esc);

        char *odd = emit("sink", p, "hw.sink", "alsa_input.we\"ird");
        check(strstr(odd, "target.object    = \"alsa_input.we\\\"ird\"") != NULL,
              "a source name is escaped in the capture target");
        free(odd);
    }

    printf("\n%s: %d checks, %d failed\n", failed == 0 ? "ok" : "FAILED", checks, failed);
    return failed == 0 ? 0 : 1;
}