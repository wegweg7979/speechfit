/* tools/ladspa_check.c - minimal LADSPA host used to verify the plugin
 * exactly the way PipeWire's filter-chain hosts it.
 *
 * stdin/stdout: interleaved f32le, 48 kHz (or -r), N channels (or -c).
 * Usage: ladspa_check -p plugin.so [-l label] [-i 0|1] [-r rate] [-c ch]
 *                     [-k portindex=value]... < raw > raw
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ladspa_min.h"

int main(int argc, char **argv)
{
    const char *plug = NULL, *label = NULL;
    int idx = 0, rate = 48000, ch = 2;
    struct { unsigned long port; float val; } ov[64];
    int nov = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (!strcmp(a, "-p") && v) { plug = v; i++; }
        else if (!strcmp(a, "-l") && v) { label = v; i++; }
        else if (!strcmp(a, "-i") && v) { idx = atoi(v); i++; }
        else if (!strcmp(a, "-r") && v) { rate = atoi(v); i++; }
        else if (!strcmp(a, "-c") && v) { ch = atoi(v); i++; }
        else if (!strcmp(a, "-k") && v) {
            unsigned long p; float x;
            if (sscanf(v, "%lu=%f", &p, &x) == 2 && nov < 64) { ov[nov].port = p; ov[nov].val = x; nov++; }
            i++;
        }
    }
    if (!plug) { fprintf(stderr, "need -p plugin.so\n"); return 2; }

    void *h = dlopen(plug, RTLD_NOW);
    if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    const LADSPA_Descriptor *(*fn)(unsigned long) =
        (const LADSPA_Descriptor *(*)(unsigned long))dlsym(h, "ladspa_descriptor");
    if (!fn) { fprintf(stderr, "no ladspa_descriptor symbol\n"); return 1; }

    const LADSPA_Descriptor *d = NULL;
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned long i = 0;; i++) {
            const LADSPA_Descriptor *c = fn(i);
            if (!c) break;
            if (label ? (c->Label && !strcmp(c->Label, label))
                      : (i == (unsigned long)idx)) { d = c; break; }
        }
        if (d) break;
    }
    if (!d) { fprintf(stderr, "descriptor not found\n"); return 1; }

    fprintf(stderr, "label        %s\n", d->Label);
    fprintf(stderr, "name         %s\n", d->Name);
    fprintf(stderr, "unique id    %lu\n", d->UniqueID);
    fprintf(stderr, "ports        %d\n", (int)d->PortCount);
    fprintf(stderr, "rt-capable   %s\n", (d->Properties & LADSPA_PROPERTY_HARD_RT_CAPABLE) ? "yes" : "no");

    LADSPA_Handle inst = d->instantiate(d, (unsigned long)rate);
    if (!inst) { fprintf(stderr, "instantiate failed\n"); return 1; }

    enum { MAXP = 64 };
    float ctl[MAXP];
    LADSPA_Data *abuf_in[MAXP], *abuf_out[MAXP];
    int nin = 0, nout = 0;
    const int block = 512;

    for (unsigned long p = 0; p < (unsigned long)d->PortCount && p < MAXP; p++) {
        const LADSPA_PortDescriptor pd = d->PortDescriptors[p];
        if (LADSPA_IS_PORT_AUDIO(pd)) {
            if (LADSPA_IS_PORT_INPUT(pd)) {
                abuf_in[nin] = (LADSPA_Data *)calloc(block, sizeof(LADSPA_Data));
                d->connect_port(inst, p, abuf_in[nin]);
                nin++;
            } else {
                abuf_out[nout] = (LADSPA_Data *)calloc(block, sizeof(LADSPA_Data));
                d->connect_port(inst, p, abuf_out[nout]);
                nout++;
            }
        } else {
            /* control default from the range hints */
            float def = 0.0f;
            const LADSPA_PortRangeHint *rh = &d->PortRangeHints[p];
            switch (rh->HintDescriptor & LADSPA_HINT_DEFAULT_MASK) {
            case LADSPA_HINT_DEFAULT_0: def = 0.0f; break;
            case LADSPA_HINT_DEFAULT_1: def = 1.0f; break;
            case LADSPA_HINT_DEFAULT_100: def = 100.0f; break;
            case LADSPA_HINT_DEFAULT_440: def = 440.0f; break;
            case LADSPA_HINT_DEFAULT_44100: def = 44100.0f; break;
            case LADSPA_HINT_DEFAULT_48000: def = 48000.0f; break;
            case LADSPA_HINT_DEFAULT_LOW:
                def = rh->LowerBound * 0.75f + rh->UpperBound * 0.25f; break;
            case LADSPA_HINT_DEFAULT_MIDDLE:
                def = (rh->LowerBound + rh->UpperBound) * 0.5f; break;
            case LADSPA_HINT_DEFAULT_HIGH:
                def = rh->LowerBound * 0.25f + rh->UpperBound * 0.75f; break;
            case LADSPA_HINT_DEFAULT_MINIMUM: def = rh->LowerBound; break;
            case LADSPA_HINT_DEFAULT_MAXIMUM: def = rh->UpperBound; break;
            default: def = 0.0f; break;
            }
            ctl[p] = def;
            for (int k = 0; k < nov; k++) if (ov[k].port == p) ctl[p] = ov[k].val;
            d->connect_port(inst, p, &ctl[p]);
        }
    }
    if (nin != ch) fprintf(stderr, "note: plugin has %d inputs, harness uses %d\n", nin, ch);
    if (d->activate) d->activate(inst);

    float *ib = (float *)malloc((size_t)block * ch * sizeof(float));
    float *ob = (float *)malloc((size_t)block * ch * sizeof(float));
    const int use = ch < nin ? ch : nin;

    for (;;) {
        size_t got = fread(ib, sizeof(float), (size_t)block * ch, stdin);
        if (got == 0) break;
        size_t frames = got / (size_t)ch;
        for (int c = 0; c < use; c++) {
            for (size_t i = 0; i < frames; i++) abuf_in[c][i] = ib[i * ch + c];
            for (size_t i = frames; i < (size_t)block; i++) abuf_in[c][i] = 0.0f;
        }
        d->run(inst, (unsigned long)frames);
        for (int c = 0; c < use; c++)
            for (size_t i = 0; i < frames; i++) ob[i * ch + c] = abuf_out[c][i];
        fwrite(ob, sizeof(float), frames * ch, stdout);
    }
    fflush(stdout);
    if (d->cleanup) d->cleanup(inst);
    dlclose(h);
    return 0;
}
