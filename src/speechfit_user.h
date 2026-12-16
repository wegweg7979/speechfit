/* src/speechfit_user.h - the user preset: the one preset whose values belong to
 * the user, stored as a small `key = value` file under
 * $XDG_CONFIG_HOME/speechfit/user.preset ($SPEECHFIT_USER_PRESET overrides the
 * path; the tests point it at a scratch dir).
 *
 * Shared by the CLI and any tool that wants to load or write it, so the keys in
 * the file and the flags that set them cannot drift apart.
 */
#ifndef SPEECHFIT_USER_H
#define SPEECHFIT_USER_H

#include <stdio.h>

#include "speechfit_presets.h"

/* The path the file is read from and written to. Pointer into a static buffer. */
const char *sf_user_preset_path(void);

/* The `user` row's defaults (the built-in speech values), by name. */
const Preset *sf_user_preset_defaults(void);

/* Apply the stored overrides to `p` (which starts as the defaults). `path` may
 * be NULL for the default. Values outside their ranges are ignored. Returns the
 * number of fields applied, or -1 when the file cannot be read. */
int sf_load_user_preset(Preset *p, const char *path);

/* Write every field of `p` to the file (creating its directory). `path` may be
 * NULL for the default. Returns 0 on success, -1 on error (with errno set). */
int sf_save_user_preset(const Preset *p, const char *path);

/* Per-preset overrides: every preset can be adjusted in the window. `user` keeps
 * its own file above; a built-in preset saves into presets/<name>.preset (same
 * format), loaded on top of the table row by the CLI for every mode. */
const char *sf_preset_override_path(const char *name);
int sf_load_preset_override(const char *name, Preset *p);
int sf_save_preset_override(const char *name, const Preset *p);
int sf_remove_preset_override(const char *name);

/* Print the effective values as the file's `key = value` lines (for `--get-user`
 * and the window's editor). */
void sf_print_user_preset(FILE *out, const Preset *p);

/* 0 when every field of `p` is inside its usable range; otherwise non-zero and
 * `err` (if given) names the field that is out. */
int sf_check_user_preset(const Preset *p, char *err, size_t err_size);

#endif
