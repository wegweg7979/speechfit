/* src/speechfit_user.c - loading, saving and checking the user preset. */
#include "speechfit_user.h"

#include <errno.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* One row per editable parameter: the key in the file, the field it sets and
 * the range a value has to sit in to be worth running. The same table drives
 * loading, checking and printing, so a key can never exist in one and not the
 * others. */
typedef struct {
    const char *key;
    const char *label;
    const char *unit;
    size_t offset;
    float lo, hi;
    int decimals;
} UserField;

#define FIELD(key, label, unit, member, lo, hi, decimals)                     \
    { key, label, unit, offsetof(Preset, member), (float)(lo), (float)(hi), decimals }

static const UserField kFields[] = {
    FIELD("hpf",          "High-pass",        "Hz",   hpf_hz,                20.0f,   500.0f, 0),
    FIELD("mud",          "Mid cut",          "dB",   mud_db,               -12.0f,     0.0f, 1),
    FIELD("pres_hz",      "Presence freq",    "Hz",   pres_hz,             1000.0f,  8000.0f, 0),
    FIELD("presence",     "Presence",         "dB",   pres_db,               -6.0f,    12.0f, 1),
    FIELD("clarity",      "Clarity",          "dB",   clar_db,               -6.0f,    12.0f, 1),
    FIELD("deess",        "De-ess amount",    "dB",   deess_max_db,           0.0f,    12.0f, 1),
    FIELD("deess_thr",    "De-ess threshold", "dB",   deess_thresh_db,      -45.0f,   -10.0f, 1),
    FIELD("threshold",    "Comp threshold",   "dBFS", comp_thresh_db,       -48.0f,     0.0f, 1),
    FIELD("ratio",        "Comp ratio",       ":1",   comp_ratio,             1.0f,    20.0f, 2),
    FIELD("attack",       "Comp attack",      "ms",   comp_attack_ms,         0.1f,   100.0f, 1),
    FIELD("release",      "Comp release",     "ms",   comp_release_ms,       10.0f,  2000.0f, 0),
    FIELD("release_tail", "Release tail",     "ms",   comp_release_tail_ms,   0.0f,  5000.0f, 0),
    FIELD("makeup",       "Makeup gain",      "dB",   comp_makeup_db,       -12.0f,    30.0f, 1),
    FIELD("knee",         "Comp knee",        "dB",   comp_knee_db,           0.0f,    24.0f, 1),
    FIELD("gate",         "Gate threshold",   "dBFS", gate_thresh_db,       -90.0f,   -20.0f, 0),
    FIELD("gate_ratio",   "Gate ratio",       ":1",   gate_ratio,             0.5f,    10.0f, 2),
    FIELD("gate_range",   "Gate range",       "dB",   gate_floor_db,          0.0f,    60.0f, 0),
    FIELD("ceiling",      "Limiter ceiling",  "dBFS", lim_ceiling_db,       -12.0f,     0.0f, 1),
};

static const int kFieldCount = (int)(sizeof(kFields) / sizeof(kFields[0]));

static float *field_ptr(Preset *p, const UserField *f)
{
    return (float *)((char *)p + f->offset);
}

static const float *field_ptr_const(const Preset *p, const UserField *f)
{
    return (const float *)((const char *)p + f->offset);
}

const char *sf_user_preset_path(void)
{
    static char path[1024];
    const char *env = getenv("SPEECHFIT_USER_PRESET");
    if (env && *env) {
        snprintf(path, sizeof(path), "%s", env);
        return path;
    }
    const char *config = getenv("XDG_CONFIG_HOME");
    if (config && *config) {
        snprintf(path, sizeof(path), "%s/speechfit/user.preset", config);
        return path;
    }
    const char *home = getenv("HOME");
    if (home && *home) {
        snprintf(path, sizeof(path), "%s/.config/speechfit/user.preset", home);
        return path;
    }
    snprintf(path, sizeof(path), "user.preset");
    return path;
}

/* The defaults are the base row of the preset table, by name. Kept out of
 * speechfit_presets.h so the table stays the one place preset numbers live. */
const Preset *sf_user_preset_defaults(void)
{
#define X(n, d, hpf, mud, ph, pd, cl, dm, dt, ct, cr, ca, cre, cret, cm, kn, gt, gr, gf, ceil) \
    { n, d, hpf, mud, ph, pd, cl, dm, dt, ct, cr, ca, cre, cret, cm, kn, gt, gr, gf, ceil },
    static const Preset table[] = { SF_PRESETS(X) };
#undef X
    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++)
        if (!strcmp(table[i].name, "user"))
            return &table[i];
    return &table[0];
}

static int parse_float(const char *text, float *out)
{
    char *end = NULL;
    errno = 0;
    const double v = strtod(text, &end);
    if (end == text || errno == ERANGE || !isfinite(v))
        return -1;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')
        end++;
    if (*end != 0 && *end != '#')
        return -1;
    *out = (float)v;
    return 0;
}

int sf_load_user_preset(Preset *p, const char *path)
{
    if (!path)
        path = sf_user_preset_path();
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;

    int applied = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '#' || *s == '\n' || *s == '\r' || *s == 0)
            continue;
        char *eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *key = s;
        char *key_end = eq;
        while (key_end > key && (key_end[-1] == ' ' || key_end[-1] == '\t'))
            *--key_end = 0;
        char *value = eq + 1;
        while (*value == ' ' || *value == '\t')
            value++;

        float v = 0.0f;
        if (parse_float(value, &v) != 0)
            continue;
        for (int i = 0; i < kFieldCount; i++) {
            if (strcmp(kFields[i].key, key) == 0) {
                /* Out-of-range values are ignored rather than clamped: a typo in
                 * the file should leave that field at its default, not quietly
                 * pick the nearest edge. */
                if (v >= kFields[i].lo && v <= kFields[i].hi) {
                    *field_ptr(p, &kFields[i]) = v;
                    applied++;
                }
                break;
            }
        }
    }
    fclose(f);
    return applied;
}

static int mkdir_parents(const char *path)
{
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return 0;
    *slash = 0;
    for (char *q = dir + 1; *q; q++) {
        if (*q != '/')
            continue;
        *q = 0;
        if (mkdir(dir, 0700) != 0 && errno != EEXIST)
            return -1;
        *q = '/';
    }
    if (mkdir(dir, 0700) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

int sf_save_user_preset(const Preset *p, const char *path)
{
    if (!path)
        path = sf_user_preset_path();
    if (mkdir_parents(path) != 0)
        return -1;

    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "# speechfit user preset - written by speechfit --save-user\n");
    fprintf(f, "# lines are key = value; values outside the range are ignored\n");
    for (int i = 0; i < kFieldCount; i++)
        fprintf(f, "%s = %.*f\n", kFields[i].key, kFields[i].decimals,
                (double)*field_ptr_const(p, &kFields[i]));
    if (fclose(f) != 0) {
        remove(tmp);
        return -1;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

/* The override directory for built-in presets: presets/<name>.preset beside the
 * user.preset file. $SPEECHFIT_PRESET_DIR overrides it for tests. */
static const char *override_dir(void)
{
    static char dir[900];
    const char *env = getenv("SPEECHFIT_PRESET_DIR");
    if (env && *env) {
        snprintf(dir, sizeof(dir), "%s", env);
        return dir;
    }
    const char *config = getenv("XDG_CONFIG_HOME");
    if (config && *config) {
        snprintf(dir, sizeof(dir), "%s/speechfit/presets", config);
        return dir;
    }
    const char *home = getenv("HOME");
    if (home && *home) {
        snprintf(dir, sizeof(dir), "%s/.config/speechfit/presets", home);
        return dir;
    }
    snprintf(dir, sizeof(dir), "presets");
    return dir;
}

static int valid_name(const char *name)
{
    if (!name || !*name)
        return 0;
    if (strlen(name) > 32)
        return 0;
    for (const char *c = name; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
            return 0;
    return 1;
}

const char *sf_preset_override_path(const char *name)
{
    if (!valid_name(name))
        return NULL;
    if (!strcmp(name, "user"))
        return sf_user_preset_path();
    static char path[1024];
    snprintf(path, sizeof(path), "%s/%s.preset", override_dir(), name);
    return path;
}

int sf_load_preset_override(const char *name, Preset *p)
{
    const char *path = sf_preset_override_path(name);
    if (!path)
        return -1;
    return sf_load_user_preset(p, path);
}

int sf_save_preset_override(const char *name, const Preset *p)
{
    const char *path = sf_preset_override_path(name);
    if (!path)
        return -1;
    return sf_save_user_preset(p, path);
}

int sf_remove_preset_override(const char *name)
{
    const char *path = sf_preset_override_path(name);
    if (!path)
        return -1;
    if (unlink(path) == 0)
        return 0;
    return errno == ENOENT ? 0 : -1;
}

void sf_print_user_preset(FILE *out, const Preset *p)
{
    for (int i = 0; i < kFieldCount; i++)
        fprintf(out, "%s = %.*f\n", kFields[i].key, kFields[i].decimals,
                (double)*field_ptr_const(p, &kFields[i]));
}

int sf_check_user_preset(const Preset *p, char *err, size_t err_size)
{
    for (int i = 0; i < kFieldCount; i++) {
        const float v = *field_ptr_const(p, &kFields[i]);
        if (!isfinite(v) || v < kFields[i].lo || v > kFields[i].hi) {
            if (err && err_size)
                snprintf(err, err_size, "%s (%s) must be between %g and %g %s",
                         kFields[i].label, kFields[i].key, (double)kFields[i].lo,
                         (double)kFields[i].hi, kFields[i].unit);
            return -1;
        }
    }
    return 0;
}
