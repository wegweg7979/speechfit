/* tools/user_check.c - the user preset file, round-tripped.
 *
 * The store is a small `key = value` file, not a binary: check it the way the
 * app uses it -- save a modified preset, load it back onto the defaults, and
 * confirm a bad line is ignored instead of corrupting the field. Also confirms
 * `--get-user`'s printed lines are exactly what the loader reads.
 *
 *   make tools/user_check && ./tools/user_check
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/speechfit_user.h"

static int checks = 0;
static int failed = 0;

static void check(int ok, const char *what)
{
    checks++;
    if (ok)
        printf("PASS  %s\n", what);
    else {
        failed++;
        printf("FAIL  %s\n", what);
    }
}

static int near(float a, float b)
{
    return fabsf(a - b) < 0.005f;
}

int main(void)
{
    char dir[] = "/tmp/speechfit-user-check-XXXXXX";
    if (!mkdtemp(dir)) {
        perror("mkdtemp");
        return 1;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/user.preset", dir);
    setenv("SPEECHFIT_USER_PRESET", path, 1);

    const Preset *defaults = sf_user_preset_defaults();
    check(defaults && strcmp(defaults->name, "user") == 0,
          "the user preset has a row in the table");
    check(defaults && near(defaults->hpf_hz, 85.0f)
              && near(defaults->comp_thresh_db, -22.0f),
          "its defaults are the speech values");

    Preset p = *defaults;
    check(sf_load_user_preset(&p, NULL) == -1, "a missing file is not an error to read");
    check(near(p.hpf_hz, 85.0f), "and leaves the defaults alone");

    Preset edited = *defaults;
    edited.hpf_hz = 120.0f;
    edited.comp_thresh_db = -28.0f;
    edited.comp_ratio = 4.5f;
    edited.lim_ceiling_db = -2.0f;
    check(sf_save_user_preset(&edited, NULL) == 0, "saving creates the directory and file");

    FILE *f = fopen(path, "r");
    check(f != NULL, "the saved file exists");
    if (f) {
        char text[4096];
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        text[n] = 0;
        fclose(f);
        check(strstr(text, "hpf = 120") != NULL, "the file carries the edited values");
        check(strstr(text, "threshold = -28") != NULL, "including the compressor threshold");
    }

    Preset loaded = *defaults;
    const int applied = sf_load_user_preset(&loaded, NULL);
    check(applied > 0, "loading the saved file applies fields");
    check(near(loaded.hpf_hz, 120.0f), "the loaded highpass is the saved one");
    check(near(loaded.comp_thresh_db, -28.0f), "the loaded threshold is the saved one");
    check(near(loaded.comp_ratio, 4.5f), "the loaded ratio is the saved one");
    check(near(loaded.lim_ceiling_db, -2.0f), "the loaded ceiling is the saved one");
    check(near(loaded.comp_makeup_db, defaults->comp_makeup_db),
          "a field the file does not change keeps its default");

    /* A hand-edited file: comments, spacing, a bad value and an unknown key. */
    f = fopen(path, "w");
    if (f) {
        fprintf(f, "# hand edited\n"
                   "ratio = 6\n"
                   "hpf = 9999\n"
                   "bogus = 1\n"
                   "ceiling -4\n"
                   "makeup = notanumber\n");
        fclose(f);
    }
    Preset hand = *defaults;
    sf_load_user_preset(&hand, NULL);
    check(near(hand.comp_ratio, 6.0f), "a hand-written key = value line is read");
    check(near(hand.hpf_hz, defaults->hpf_hz), "an out-of-range value is ignored");
    check(near(hand.lim_ceiling_db, defaults->lim_ceiling_db),
          "a line without = is ignored");
    check(near(hand.comp_makeup_db, defaults->comp_makeup_db),
          "a non-numeric value is ignored");

    /* --get-user prints the file format, so printing then loading agrees. */
    char *printed = NULL;
    size_t size = 0;
    FILE *out = open_memstream(&printed, &size);
    sf_print_user_preset(out, &edited);
    fclose(out);
    f = fopen(path, "w");
    if (f) {
        fwrite(printed, 1, size, f);
        fclose(f);
    }
    Preset round = *defaults;
    sf_load_user_preset(&round, NULL);
    check(near(round.hpf_hz, edited.hpf_hz) && near(round.comp_thresh_db, edited.comp_thresh_db)
              && near(round.comp_ratio, edited.comp_ratio)
              && near(round.lim_ceiling_db, edited.lim_ceiling_db),
          "the printed lines load back to the same preset");
    free(printed);

    /* Out-of-range settings are refused before anything is written. */
    Preset bad = *defaults;
    bad.comp_ratio = 99.0f;
    char err[128] = "";
    check(sf_check_user_preset(&bad, err, sizeof(err)) != 0, "an out-of-range ratio fails the check");
    check(strstr(err, "ratio") != NULL, "and the error names the field");
    check(sf_check_user_preset(&edited, err, sizeof(err)) == 0, "a valid preset passes the check");

    /* Per-preset overrides: user keeps its file, a built-in gets presets/<name>.preset. */
    char override_dir[512];
    snprintf(override_dir, sizeof(override_dir), "%s/presets", dir);
    setenv("SPEECHFIT_PRESET_DIR", override_dir, 1);
    check(strcmp(sf_preset_override_path("user"), path) == 0,
          "the user preset keeps its own file");
    const char *la2a_path = sf_preset_override_path("la2a");
    check(la2a_path && strstr(la2a_path, "/presets/la2a.preset") != NULL,
          "a built-in preset's override lives under presets/");
    check(sf_preset_override_path("../evil") == NULL, "a path-like preset name is refused");
    check(sf_preset_override_path("a/b") == NULL, "a name with a separator is refused");

    Preset la2a = *defaults;
    la2a.hpf_hz = 155.0f;
    check(sf_save_preset_override("la2a", &la2a) == 0, "saving a built-in override creates the file");
    Preset loaded_la2a = *defaults;
    check(sf_load_preset_override("la2a", &loaded_la2a) > 0
              && near(loaded_la2a.hpf_hz, 155.0f),
          "loading the built-in override applies it on top of the defaults");
    check(sf_remove_preset_override("la2a") == 0, "removing the override works");
    Preset after_reset = *defaults;
    check(sf_load_preset_override("la2a", &after_reset) == -1
              && near(after_reset.hpf_hz, defaults->hpf_hz),
          "after a reset there is no override left");
    check(sf_remove_preset_override("la2a") == 0, "removing a missing override is not an error");

    unlink(path);
    rmdir(dir);
    printf("\n%s: %d checks, %d failed\n", failed == 0 ? "ok" : "FAILED", checks, failed);
    return failed == 0 ? 0 : 1;
}
