/* tools/live_check.c - a running chain takes changed settings without a restart.
 *
 * Loads speechfit.so the way a PipeWire filter-chain host does, connects the
 * control ports once, and streams audio through it. Then it writes new values
 * to the live parameter file (the same API `speechfit --live` uses) while the
 * instance keeps running, and checks that the output changed -- with the
 * control ports untouched and no re-instantiation.
 *
 * Also checks the baseline rule: parameters written BEFORE activate must not
 * override the control ports the chain started with.
 *
 * Usage: tools/live_check [plugin.so]
 */
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/ladspa_min.h"
#include "../src/speechfit_dsp.h"
#include "../src/speechfit_shared.h"

#define RATE 48000
#define BLOCK 512
#define FRAMES 12000 /* 0.25 s per measurement */

/* near-neutral speech chain: only the high-pass changes between the two
 * blocks, so the RMS difference is the high-pass and nothing else */
static void set_block(SfParamBlock *b, float hpf)
{
    memset(b, 0, sizeof(*b));
    b->v[0]  = hpf;       /* highpass */
    b->v[1]  = 0.0f;      /* mid cut */
    b->v[2]  = 2800.0f;   /* presence hz */
    b->v[3]  = 0.0f;      /* presence db */
    b->v[4]  = 0.0f;      /* clarity */
    b->v[5]  = 0.0f;      /* deess max */
    b->v[6]  = 0.0f;      /* deess thr */
    b->v[7]  = 0.0f;      /* comp threshold */
    b->v[8]  = 1.0f;      /* ratio */
    b->v[9]  = 1.0f;      /* attack */
    b->v[10] = 100.0f;    /* release */
    b->v[11] = 0.0f;      /* release tail */
    b->v[12] = 0.0f;      /* makeup */
    b->v[13] = 6.0f;      /* knee */
    b->v[14] = -90.0f;    /* gate off */
    b->v[15] = 1.0f;      /* gate ratio */
    b->v[16] = 18.0f;     /* gate range */
    b->v[17] = 0.0f;      /* ceiling */
}

static double measure(const LADSPA_Descriptor *d, LADSPA_Handle inst,
                      const float *src, float *inL, float *inR,
                      float *outL, float *outR)
{
    int done = 0;
    double sq = 0.0;
    while (done + BLOCK <= FRAMES) {
        memcpy(inL, src + done, BLOCK * sizeof(float));
        memcpy(inR, src + done, BLOCK * sizeof(float));
        d->run(inst, BLOCK);
        for (int i = 0; i < BLOCK; i++)
            sq += (double)outL[i] * outL[i] + (double)outR[i] * outR[i];
        done += BLOCK;
    }
    return sqrt(sq / (2.0 * done));
}

int main(int argc, char **argv)
{
    const char *plug = (argc > 1) ? argv[1] : "./speechfit.so";
    char tmp[] = "/tmp/sf-live-XXXXXX";
    if (!mkdtemp(tmp)) { perror("mkdtemp"); return 1; }
    char shared[512], lock[600];
    snprintf(shared, sizeof(shared), "%s/live.shared", tmp);
    snprintf(lock, sizeof(lock), "%s.lock", shared);
    setenv("XDG_RUNTIME_DIR", tmp, 1);
    setenv("SPEECHFIT_SHARED", shared, 1);

    int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

    void *h = dlopen(plug, RTLD_NOW);
    if (!h) { fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    const LADSPA_Descriptor *(*fn)(unsigned long) =
        (const LADSPA_Descriptor *(*)(unsigned long))dlsym(h, "ladspa_descriptor");
    if (!fn) { fprintf(stderr, "no ladspa_descriptor\n"); return 1; }
    const LADSPA_Descriptor *d = NULL;
    for (unsigned long i = 0;; i++) {
        const LADSPA_Descriptor *c = fn(i);
        if (!c) break;
        if (c->Label && !strcmp(c->Label, "speechfit_stereo")) { d = c; break; }
    }
    if (!d) { fprintf(stderr, "speechfit_stereo not found\n"); return 1; }

    /* The 440 Hz test tone: a 4th-order HPF at 4 kHz must crush it. */
    static float src[FRAMES];
    for (int i = 0; i < FRAMES; i++)
        src[i] = 0.25f * (float)sin(2.0 * 3.14159265358979323846 * 440.0 * i / (double)RATE);

    /* 1. A parameter block written BEFORE activate is stale by definition: the
     *    chain must start with the control ports it was instantiated with. */
    SfParamBlock stale, live;
    set_block(&stale, 4000.0f);
    SfShared *w = sf_shared_open(shared, 1);
    CHECK(w != NULL, "could not open the shared file for writing");
    if (w) sf_shared_write_params(w, &stale);
    CHECK(w && sf_shared_initialised(w), "a written shared file must read as initialised");

    LADSPA_Handle inst = d->instantiate(d, RATE);
    CHECK(inst != NULL, "instantiate failed");
    if (!inst) return 1;

    static float inL[BLOCK], inR[BLOCK], outL[BLOCK], outR[BLOCK];
    /* control ports: port 4+i is control i; hpf=20 Hz, Bypass (port 22) = 0 */
    static float ctl[19] = { 20.0f, 0.0f, 2800.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             1.0f, 1.0f, 100.0f, 0.0f, 0.0f, 6.0f, -90.0f, 1.0f,
                             18.0f, 0.0f, 0.0f };
    d->connect_port(inst, 0, inL);
    d->connect_port(inst, 1, inR);
    d->connect_port(inst, 2, outL);
    d->connect_port(inst, 3, outR);
    for (int i = 0; i < 19; i++)
        d->connect_port(inst, (unsigned long)(4 + i), &ctl[i]);
    if (d->activate) d->activate(inst);

    const double rA = measure(d, inst, src, inL, inR, outL, outR);
    CHECK(rA > 0.10, "stale pre-activate block overrode the ports (rms %.4f)", rA);

    /* 2. Now write the same parameters LIVE while the instance keeps running. */
    set_block(&live, 4000.0f);
    sf_shared_write_params(w, &live);

    const double rB = measure(d, inst, src, inL, inR, outL, outR);
    CHECK(ctl[0] == 20.0f, "the control port changed (%.1f); the test wrote no port", ctl[0]);
    CHECK(rA > 3.0 * rB, "live block did not apply without restart (ports rms %.4f, live rms %.4f)", rA, rB);

    /* 3. PipeWire suspends an idle filter-chain node and calls activate() again
     *    when audio resumes. That must NOT drop the live values back to the
     *    static control ports. */
    if (d->activate) d->activate(inst);
    const double rC = measure(d, inst, src, inL, inR, outL, outR);
    CHECK(rC < rA / 3.0, "re-activate dropped the live parameters back to the ports (rms %.4f, expected < %.4f)",
          rC, rA / 3.0);

    /* 4. A live value must not be clamped to a narrower range than the
     *    presets carry: the 1176's 0.1 ms attack used to hit the LADSPA
     *    hint floor of 0.5 ms on exactly this path (read_live clamps to the
     *    hints; the control-port path does not), so the live chain ran a
     *    different attack than every other path claimed. The meter file
     *    publishes the parameters in force -- read the attack back. */
    set_block(&live, 20.0f);
    live.v[9] = 0.1f; /* comp attack, the 1176's */
    sf_shared_write_params(w, &live);
    (void)measure(d, inst, src, inL, inR, outL, outR);
    {
        char meter_path[600];
        snprintf(meter_path, sizeof(meter_path), "%s/speechfit-meter-sink", tmp);
        SfMeter m;
        memset(&m, 0, sizeof(m));
        FILE *mf = fopen(meter_path, "rb");
        const size_t got = mf ? fread(&m, 1, sizeof(m), mf) : 0;
        if (mf) fclose(mf);
        CHECK(got == sizeof(m) && m.magic == SF_METER_MAGIC,
              "no meter file to read the applied parameters back from");
        if (got == sizeof(m))
            CHECK(m.applied[9] == 0.1f,
                  "live attack 0.1 ms was clamped (applied %.3f)", (double)m.applied[9]);
    }

    if (!failures)
        printf("PASS live params apply without restart (ports hpf 20 -> rms %.4f, live hpf 4000 -> rms %.4f, after re-activate rms %.4f, port still %.1f)\n",
               rA, rB, rC, ctl[0]);

    if (d->cleanup) d->cleanup(inst);
    if (w) sf_shared_close(w);
    dlclose(h);
    unlink(shared);
    unlink(lock);
    rmdir(tmp);
    return failures ? 1 : 0;
}
