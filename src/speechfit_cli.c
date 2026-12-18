/* speechfit_cli.c - command line front end for the speechfit DSP chain.
 *
 *  file mode :  speechfit in.mp3 out.wav      (ffmpeg handles any format)
 *  raw mode  :  speechfit --raw  (f32le interleaved on stdin -> stdout)
 *  conf      :  speechfit --emit-conf --media sink --target NAME
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "speechfit_dsp.h"
#include "speechfit_emit.h"
#include "speechfit_presets.h"
#include "speechfit_shared.h"
#include "speechfit_user.h"

#define X(n, d, hpf, mud, ph, pd, cl, dm, dt, ct, cr, ca, cre, cret, cm, kn, gt, gr, gf, ceil) \
    { n, d, hpf, mud, ph, pd, cl, dm, dt, ct, cr, ca, cre, cret, cm, kn, gt, gr, gf, ceil },
static const Preset g_presets[] = {
    SF_PRESETS(X)
};
#undef X
static const int g_npresets = (int)(sizeof(g_presets) / sizeof(g_presets[0]));

static void usage(void)
{
    printf(
"speechfit - speech-optimised compressor + limiter\n"
"\n"
"File mode:\n"
"  speechfit [opts] INPUT [OUTPUT]        any format ffmpeg can read/write\n"
"  speechfit --raw [opts]                 f32le interleaved stdin -> stdout\n"
"\nOptions:\n"
"  -p, --preset NAME   speech (default) | call | gentle | noisy | la2a | 1176 | cl1b | user\n"
"  -r, --rate HZ       sample rate            (default 48000)\n"
"  -c, --channels N    channels, 1 or 2       (default 2)\n"
"  -b, --block N       frames per block       (default 1024)\n"
"      --stats         print in/out levels on stderr\n"
"      --params        print the active parameters and exit\n"
"      --list          list presets and exit\n"
"      --save-user     save the effective settings (preset + overrides) to the user preset file\n"
"      --save-preset   save the effective settings to the selected preset's file\n"
"      --reset-preset  drop the selected preset's stored adjustments\n"
"      --get-user      print the user preset's effective key = value lines\n"
"      --get-values    print the selected preset's effective key = value lines\n"
"      --live          write the effective settings to the live parameter file\n"
"                      (a running chain applies them without a PipeWire restart)\n"
"      --emit-conf     print a PipeWire filter-chain config and exit\n"
"      --media TYPE    sink (default) | mic\n"
"      --plugin PATH   plugin .so for --emit-conf\n"
"      --target NAME   hardware node to attach to (default: unset)\n"
"      --hpf HZ --mud DB --presence DB --presence-hz HZ --clarity DB\n"
"      --deess DB --deess-thr DB --threshold DB --ratio R --attack MS\n"
"      --release MS --release-tail MS --makeup DB --knee DB --gate DB\n"
"      --gate-ratio R\n"
"      --gate-range DB --ceiling DB\n"
"  -h, --help\n");
}

static void dump_params(const Preset *p)
{
    printf("preset          %s  (%s)\n", p->name, p->desc);
    printf("highpass        %.0f Hz  (4th order)\n", p->hpf_hz);
    printf("mid cut         %.1f dB @ %.0f Hz\n", p->mud_db, SF_MUD_HZ);
    printf("presence        %+.1f dB @ %.0f Hz\n", p->pres_db, p->pres_hz);
    printf("clarity         %+.1f dB @ %.0f Hz\n", p->clar_db, SF_CLAR_HZ);
    printf("de-esser        up to %.1f dB @ %.0f Hz, threshold %.0f dB\n",
           p->deess_max_db, SF_DEESS_HZ, p->deess_thresh_db);
    printf("compressor      %.0f dBFS RMS, %.1f:1, %.1f/%.0f ms%s, knee %.1f, makeup %.1f dB\n",
           p->comp_thresh_db, p->comp_ratio, p->comp_attack_ms,
           p->comp_release_ms,
           p->comp_release_tail_ms > 1.0f ? " + tail" : "",
           p->comp_knee_db, p->comp_makeup_db);
    if (p->comp_release_tail_ms > 1.0f)
        printf("release tail    %.0f ms after the first half of the reduction "
               "(two-stage release)\n", p->comp_release_tail_ms);
    printf("expander        %.0f dBFS, %.1f:1, range -%.0f dB%s\n",
           p->gate_thresh_db, p->gate_ratio, p->gate_floor_db,
           p->gate_thresh_db <= -89.0f ? " (off)" : "");
    printf("limiter         %.1f dBFS ceiling, %.0f ms look-ahead\n",
           p->lim_ceiling_db, SF_LIM_LOOK);
}

/* -------- emit a PipeWire filter-chain config -------- */

/* -------- helpers -------- */
static char *shell_quote(const char *s)
{
    size_t n = strlen(s);
    char *o = (char *)malloc(n * 4 + 3);
    if (!o) return NULL;
    char *d = o;
    *d++ = '\'';
    for (const char *c = s; *c; c++) {
        if (*c == '\'') { *d++ = '\''; *d++ = '\\'; *d++ = '\''; *d++ = '\''; }
        else *d++ = *c;
    }
    *d++ = '\'';
    *d = 0;
    return o;
}

static int have_ext_audio(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot && strlen(dot) > 1;
}

/* map a file extension to an ffmpeg demuxer so probing can't be ambiguous */
static const char *demuxer_for(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return NULL;
    static const struct { const char *ext, *fmt; } m[] = {
        { ".wav",  "wav"  }, { ".wave", "wav"  },
        { ".flac", "flac" }, { ".mp3",  "mp3"  },
        { ".ogg",  "ogg"  }, { ".oga",  "ogg"  }, { ".opus", "ogg" },
        { ".m4a",  "mov"  }, { ".mp4",  "mov"  }, { ".mov",  "mov"  },
        { ".aac",  "aac"  }, { ".webm", "matroska,webm" },
        { ".mkv",  "matroska,webm" }, { ".aif", "aiff" }, { ".aiff", "aiff" },
        { ".wma",  "asf"  }, { ".caf",  "caf"  },
    };
    for (size_t i = 0; i < sizeof(m) / sizeof(m[0]); i++) {
        const size_t n = strlen(m[i].ext);
        const size_t s = strlen(dot);
        if (s == n) {
            size_t j = 0;
            while (j < n && tolower((unsigned char)dot[j]) == m[i].ext[j]) j++;
            if (j == n) return m[i].fmt;
        }
    }
    return NULL;
}

/* read one integer field of the first audio stream via ffprobe */
static int probe_int(const char *path, const char *field, int *out)
{
    char *q = shell_quote(path);
    if (!q) return -1;
    char cmd[1200];
    snprintf(cmd, sizeof(cmd),
             "ffprobe -v error -select_streams a:0 -show_entries stream=%s "
             "-of default=nw=1:nk=1 %s", field, q);
    free(q);
    FILE *f = popen(cmd, "r");
    if (!f) return -1;
    int v = 0;
    int ok = (fscanf(f, "%d", &v) == 1);
    pclose(f);
    if (!ok) return -1;
    *out = v;
    return 0;
}

int main(int argc, char **argv)
{
    const char *preset_name = "speech";
    const char *in_path = NULL, *out_path = NULL;
    const char *emit_media = "sink", *emit_plugin = NULL, *emit_target = NULL;
    int rate = 48000, channels = 2, block = 1024;
    int rate_set = 0, ch_set = 0;
    int raw = 0, stats = 0, do_params = 0, do_list = 0, do_conf = 0;
    int do_save_user = 0, do_get_user = 0, do_get_values = 0, do_live = 0;
    int do_save_preset = 0, do_reset_preset = 0;

    /* overrides: NAN = use preset */
    float o_hpf = NAN, o_mud = NAN, o_pres = NAN, o_pres_hz = NAN, o_clar = NAN;
    float o_deess = NAN, o_deess_thr = NAN, o_thr = NAN, o_ratio = NAN;
    float o_att = NAN, o_rel = NAN, o_rel_tail = NAN, o_makeup = NAN, o_knee = NAN;
    float o_gate = NAN, o_gr = NAN, o_grange = NAN, o_ceil = NAN;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = (i + 1 < argc) ? argv[i + 1] : NULL;
#define NEED() do { if (!v) { fprintf(stderr, "%s needs a value\n", a); return 2; } i++; } while (0)
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        else if (!strcmp(a, "-p") || !strcmp(a, "--preset")) { NEED(); preset_name = v; }
        else if (!strcmp(a, "-r") || !strcmp(a, "--rate")) { NEED(); rate = atoi(v); rate_set = 1; }
        else if (!strcmp(a, "-c") || !strcmp(a, "--channels")) { NEED(); channels = atoi(v); ch_set = 1; }
        else if (!strcmp(a, "-b") || !strcmp(a, "--block")) { NEED(); block = atoi(v); }
        else if (!strcmp(a, "--raw")) raw = 1;
        else if (!strcmp(a, "--stats")) stats = 1;
        else if (!strcmp(a, "--params")) do_params = 1;
        else if (!strcmp(a, "--list")) do_list = 1;
        else if (!strcmp(a, "--save-user")) do_save_user = 1;
        else if (!strcmp(a, "--get-user")) do_get_user = 1;
        else if (!strcmp(a, "--get-values")) do_get_values = 1;
        else if (!strcmp(a, "--live")) do_live = 1;
        else if (!strcmp(a, "--save-preset")) do_save_preset = 1;
        else if (!strcmp(a, "--reset-preset")) do_reset_preset = 1;
        else if (!strcmp(a, "--emit-conf")) do_conf = 1;
        else if (!strcmp(a, "--media")) { NEED(); emit_media = v; }
        else if (!strcmp(a, "--plugin")) { NEED(); emit_plugin = v; }
        else if (!strcmp(a, "--target")) { NEED(); emit_target = v; }
        else if (!strcmp(a, "--hpf")) { NEED(); o_hpf = (float)atof(v); }
        else if (!strcmp(a, "--mud")) { NEED(); o_mud = (float)atof(v); }
        else if (!strcmp(a, "--presence")) { NEED(); o_pres = (float)atof(v); }
        else if (!strcmp(a, "--presence-hz")) { NEED(); o_pres_hz = (float)atof(v); }
        else if (!strcmp(a, "--clarity")) { NEED(); o_clar = (float)atof(v); }
        else if (!strcmp(a, "--deess")) { NEED(); o_deess = (float)atof(v); }
        else if (!strcmp(a, "--deess-thr")) { NEED(); o_deess_thr = (float)atof(v); }
        else if (!strcmp(a, "--threshold")) { NEED(); o_thr = (float)atof(v); }
        else if (!strcmp(a, "--ratio")) { NEED(); o_ratio = (float)atof(v); }
        else if (!strcmp(a, "--attack")) { NEED(); o_att = (float)atof(v); }
        else if (!strcmp(a, "--release")) { NEED(); o_rel = (float)atof(v); }
        else if (!strcmp(a, "--release-tail")) { NEED(); o_rel_tail = (float)atof(v); }
        else if (!strcmp(a, "--makeup")) { NEED(); o_makeup = (float)atof(v); }
        else if (!strcmp(a, "--knee")) { NEED(); o_knee = (float)atof(v); }
        else if (!strcmp(a, "--gate")) { NEED(); o_gate = (float)atof(v); }
        else if (!strcmp(a, "--gate-ratio")) { NEED(); o_gr = (float)atof(v); }
        else if (!strcmp(a, "--gate-range")) { NEED(); o_grange = (float)atof(v); }
        else if (!strcmp(a, "--ceiling")) { NEED(); o_ceil = (float)atof(v); }
        else if (a[0] == '-') { fprintf(stderr, "unknown option %s\n", a); return 2; }
        else if (!in_path) in_path = a;
        else if (!out_path) out_path = a;
        else { fprintf(stderr, "too many arguments\n"); return 2; }
#undef NEED
    }

    if (do_list) {
        for (int i = 0; i < g_npresets; i++)
            printf("%-8s %s\n", g_presets[i].name, g_presets[i].desc);
        return 0;
    }

    int pi = -1;
    for (int i = 0; i < g_npresets; i++)
        if (!strcmp(g_presets[i].name, preset_name)) pi = i;
    if (pi < 0) { fprintf(stderr, "unknown preset '%s' (try --list)\n", preset_name); return 2; }
    Preset p = g_presets[pi];

    /* Every preset starts from the table's values and takes whatever its stored
     * override file changes (`user.preset` for `user`, presets/<name>.preset for
     * the built-ins); a missing file simply means "still the defaults". */
    sf_load_preset_override(p.name, &p);
    /* --get-user always answers for the user preset, whichever preset the
     * command line named (the default is `speech`, not `user`). */
    if (do_get_user && strcmp(p.name, "user") != 0) {
        p = *sf_user_preset_defaults();
        sf_load_preset_override("user", &p);
    }

    if (!isnan(o_hpf))     p.hpf_hz = o_hpf;
    if (!isnan(o_mud))     p.mud_db = o_mud;
    if (!isnan(o_pres))    p.pres_db = o_pres;
    if (!isnan(o_pres_hz)) p.pres_hz = o_pres_hz;
    if (!isnan(o_clar))    p.clar_db = o_clar;
    if (!isnan(o_deess))   p.deess_max_db = o_deess;
    if (!isnan(o_deess_thr)) p.deess_thresh_db = o_deess_thr;
    if (!isnan(o_thr))     p.comp_thresh_db = o_thr;
    if (!isnan(o_ratio))   p.comp_ratio = o_ratio;
    if (!isnan(o_att))     p.comp_attack_ms = o_att;
    if (!isnan(o_rel))     p.comp_release_ms = o_rel;
    if (!isnan(o_rel_tail)) p.comp_release_tail_ms = o_rel_tail;
    if (!isnan(o_makeup))  p.comp_makeup_db = o_makeup;
    if (!isnan(o_knee))    p.comp_knee_db = o_knee;
    if (!isnan(o_gate))    p.gate_thresh_db = o_gate;
    if (!isnan(o_gr))      p.gate_ratio = o_gr;
    if (!isnan(o_grange))  p.gate_floor_db = o_grange;
    if (!isnan(o_ceil))    p.lim_ceiling_db = o_ceil;

    if (do_live) {
        SfParamBlock b;
        b.v[0]  = p.hpf_hz;            b.v[1]  = p.mud_db;
        b.v[2]  = p.pres_hz;           b.v[3]  = p.pres_db;
        b.v[4]  = p.clar_db;           b.v[5]  = p.deess_max_db;
        b.v[6]  = p.deess_thresh_db;   b.v[7]  = p.comp_thresh_db;
        b.v[8]  = p.comp_ratio;        b.v[9]  = p.comp_attack_ms;
        b.v[10] = p.comp_release_ms;   b.v[11] = p.comp_release_tail_ms;
        b.v[12] = p.comp_makeup_db;    b.v[13] = p.comp_knee_db;
        b.v[14] = p.gate_thresh_db;    b.v[15] = p.gate_ratio;
        b.v[16] = p.gate_floor_db;     b.v[17] = p.lim_ceiling_db;
        char path[512];
        if (sf_shared_default_path(path, sizeof(path)) != 0) {
            fprintf(stderr, "speechfit: no XDG_RUNTIME_DIR (or SPEECHFIT_SHARED) for the live parameter file\n");
            return 1;
        }
        SfShared *sh = sf_shared_open(path, 1);
        if (!sh) {
            fprintf(stderr, "speechfit: could not open the live parameter file %s\n", path);
            return 1;
        }
        sf_shared_write_params(sh, &b);
        sf_shared_close(sh);
        printf("live: applied preset %s to %s\n", p.name, path);
        return 0;
    }

    if (do_get_values) { sf_print_user_preset(stdout, &p); return 0; }
    if (do_get_user) { sf_print_user_preset(stdout, &p); return 0; }
    if (do_save_user) {
        char err[160];
        if (sf_check_user_preset(&p, err, sizeof(err)) != 0) {
            fprintf(stderr, "speechfit: %s\n", err);
            return 2;
        }
        if (sf_save_user_preset(&p, NULL) != 0) {
            fprintf(stderr, "speechfit: could not write %s: %s\n",
                    sf_user_preset_path(), strerror(errno));
            return 1;
        }
        printf("saved user preset to %s\n", sf_user_preset_path());
        return 0;
    }

    if (do_save_preset || do_reset_preset) {
        char err[160];
        if (do_save_preset) {
            if (sf_check_user_preset(&p, err, sizeof(err)) != 0) {
                fprintf(stderr, "speechfit: %s\n", err);
                return 2;
            }
            const char *path = sf_preset_override_path(p.name);
            if (!path || sf_save_preset_override(p.name, &p) != 0) {
                fprintf(stderr, "speechfit: could not write the %s preset: %s\n",
                        p.name, strerror(errno));
                return 1;
            }
            printf("saved preset %s to %s\n", p.name, path);
            return 0;
        }
        const char *path = sf_preset_override_path(p.name);
        if (!path || sf_remove_preset_override(p.name) != 0) {
            fprintf(stderr, "speechfit: could not reset the %s preset: %s\n",
                    p.name, strerror(errno));
            return 1;
        }
        printf("reset preset %s to built-in values\n", p.name);
        return 0;
    }

    if (do_params) { dump_params(&p); return 0; }
    if (do_conf) { sf_emit_conf(stdout, emit_media, &p, emit_plugin, emit_target); return 0; }

    if (!raw && !in_path) { usage(); return 2; }

    /* file mode: follow the source's own rate/channels unless overridden */
    if (!raw) {
        int pr = 0, pc = 0;
        if (!rate_set && probe_int(in_path, "sample_rate", &pr) == 0 && pr >= 8000 && pr <= 192000)
            rate = pr;
        if (!ch_set && probe_int(in_path, "channels", &pc) == 0 && pc >= 1) {
            channels = pc > 2 ? 2 : pc;
            if (pc > 2)
                fprintf(stderr, "note: %d input channels, downmixing to stereo\n", pc);
        }
    }

    if (channels < 1 || channels > 2) { fprintf(stderr, "channels must be 1 or 2\n"); return 2; }
    if (rate < 8000 || rate > 192000) { fprintf(stderr, "bad rate\n"); return 2; }
    if (block < 64) block = 64;

    SfState st;
    if (sf_init(&st, rate, channels) != 0) { fprintf(stderr, "dsp init failed\n"); return 1; }
    st.hpf_hz = p.hpf_hz;  st.mud_hz = SF_MUD_HZ;      st.mud_db = p.mud_db;
    st.pres_hz = p.pres_hz; st.pres_db = p.pres_db;
    st.clar_hz = SF_CLAR_HZ;  st.clar_db = p.clar_db;
    st.deess_hz = SF_DEESS_HZ; st.deess_max_db = p.deess_max_db;
    st.deess_thresh_db = p.deess_thresh_db;
    st.comp_thresh_db = p.comp_thresh_db; st.comp_ratio = p.comp_ratio;
    st.comp_attack_ms = p.comp_attack_ms; st.comp_release_ms = p.comp_release_ms;
    st.comp_release_tail_ms = p.comp_release_tail_ms;
    st.comp_makeup_db = p.comp_makeup_db; st.comp_knee_db = p.comp_knee_db;
    st.gate_thresh_db = p.gate_thresh_db; st.gate_ratio = p.gate_ratio;
    st.gate_floor_db = p.gate_floor_db;
    st.lim_ceiling_db = p.lim_ceiling_db; st.lim_lookahead_ms = SF_LIM_LOOK;
    st.lim_release_ms = SF_LIM_REL;
    sf_apply(&st);

    FILE *fin = stdin, *fout = stdout;
    char *cmd_in = NULL, *cmd_out = NULL;
    if (!raw) {
        if (!out_path) {
            /* no output given: write next to input with a suffix */
            fprintf(stderr, "need an output path\n");
            return 2;
        }
        if (!have_ext_audio(out_path)) {
            fprintf(stderr, "output needs an extension so ffmpeg can pick a codec\n");
            return 2;
        }
        char *qi = shell_quote(in_path);
        char *qo = shell_quote(out_path);
        const char *dmx = demuxer_for(in_path);
        char hint[64];
        hint[0] = 0;
        if (dmx) snprintf(hint, sizeof(hint), "-f %s ", dmx);
        size_t n1 = strlen(qi) + 320;
        char *c1 = (char *)malloc(n1);
        snprintf(c1, n1,
                 "ffmpeg -nostdin -v error %s-i %s -map 0:a:0 -f f32le -acodec pcm_f32le -ac %d -ar %d -",
                 hint, qi, channels, rate);
        size_t n2 = strlen(qo) + 256;
        char *c2 = (char *)malloc(n2);
        snprintf(c2, n2,
                 "ffmpeg -nostdin -y -v error -f f32le -acodec pcm_f32le -ac %d -ar %d -i - %s",
                 channels, rate, qo);
        free(qi); free(qo);
        fin = popen(c1, "r");
        if (!fin) { fprintf(stderr, "ffmpeg decode failed to start\n"); return 1; }
        fout = popen(c2, "w");
        if (!fout) { fprintf(stderr, "ffmpeg encode failed to start\n"); return 1; }
        cmd_in = c1; cmd_out = c2;
    }

    float *buf = (float *)malloc((size_t)block * channels * sizeof(float));
    if (!buf) return 1;

    double ipk = 0, isq = 0, opk = 0, osq = 0;
    long long total = 0;

    for (;;) {
        size_t got = fread(buf, sizeof(float), (size_t)block * channels, fin);
        if (got == 0) break;
        if (got % (size_t)channels) got -= got % (size_t)channels;
        int frames = (int)(got / (size_t)channels);
        if (frames <= 0) break;

        if (stats) {
            const float fp = sf_buf_peak(buf, frames, channels);
            const float fr = sf_buf_rms(buf, frames, channels);
            if (fp > ipk) ipk = fp;
            isq += (double)fr * fr * frames * channels;
        }

        sf_process(&st, buf, frames);

        if (stats) {
            const float fp = sf_buf_peak(buf, frames, channels);
            const float fr = sf_buf_rms(buf, frames, channels);
            if (fp > opk) opk = fp;
            osq += (double)fr * fr * frames * channels;
        }

        if (fwrite(buf, sizeof(float), got, fout) != got) {
            fprintf(stderr, "write failed\n");
            break;
        }
        total += frames;
    }

    free(buf);
    if (!raw) {
        pclose(fin);
        int rc2 = pclose(fout);
        if (rc2 != 0) fprintf(stderr, "encoder exited %d\n", rc2);
        free(cmd_in); free(cmd_out);
    } else {
        fflush(stdout);
    }

    if (stats) {
        const double n = (double)(total * channels);
        fprintf(stderr,
                "frames %lld  %.2f s @ %d Hz %dch\n"
                "in : peak %6.2f dBFS  rms %6.2f dBFS\n"
                "out: peak %6.2f dBFS  rms %6.2f dBFS   rms gain %+5.2f dB\n",
                total, (double)total / rate, rate, channels,
                sf_lin_to_db(ipk), sf_lin_to_db(sqrt(isq / (n > 0 ? n : 1))),
                sf_lin_to_db(opk), sf_lin_to_db(sqrt(osq / (n > 0 ? n : 1))),
                sf_lin_to_db(sqrt(osq / (n > 0 ? n : 1))) - sf_lin_to_db(sqrt(isq / (n > 0 ? n : 1))));
    }

    sf_free(&st);
    return 0;
}