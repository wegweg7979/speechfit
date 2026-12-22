/* speechfit_shared.c - speechfit's live parameter file on top of glue_shared.
 *
 * speechfit owns the parameter layout; glue_shared owns the file lock, mapping,
 * extension/backup, recovery and seqlock. No legacy layout exists yet, so the
 * legacy magic/size are zero (no migration path needed).
 */
#include "speechfit_shared.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "glue_shared.h"

/* There is no legacy speechfit shared layout. The glue only migrates when both
 * the magic matches AND the file is at least legacy_size; using a reserved
 * magic and an impossible size keeps a fresh file (zeros) or a corrupt file
 * from ever taking that branch -- both must be reset instead. */
#define SF_SHARED_MAGIC_LEGACY 0x53465330u /* "SFS0": reserved, never written */
#define SF_SHARED_LEGACY_SIZE  ((size_t)1 << 50)

static void sf_shared_reset(GlueShared *g, void *user)
{
    (void)g;
    SfShared *sh = (SfShared *)user;
    memset(sh, 0, sizeof(*sh));
    sh->magic = SF_SHARED_MAGIC;
    sh->schema = SF_SCHEMA;
    sh->seq = 0;
    sh->pseq = 0;
}

static GlueShared sf_desc(const SfShared *sh)
{
    GlueShared g;
    glue_shared_desc(&g, (void *)sh, SF_SHARED_SIZE, SF_SHARED_MAGIC, SF_SCHEMA,
                     offsetof(SfShared, params),
                     offsetof(SfShared, pseq) - offsetof(SfShared, params),
                     offsetof(SfShared, magic), offsetof(SfShared, schema),
                     offsetof(SfShared, seq), offsetof(SfShared, pseq));
    return g;
}

SfShared *sf_shared_open(const char *path, int create)
{
    if (!path || !*path) return NULL;
    GlueShared g;
    void *mem = glue_shared_open(&g, path, create, SF_SHARED_MAGIC, SF_SCHEMA,
                                 SF_SHARED_SIZE,
                                 offsetof(SfShared, params),
                                 offsetof(SfShared, pseq) - offsetof(SfShared, params),
                                 offsetof(SfShared, magic), offsetof(SfShared, schema),
                                 offsetof(SfShared, seq), offsetof(SfShared, pseq),
                                 SF_SHARED_MAGIC_LEGACY, SF_SHARED_LEGACY_SIZE,
                                 sf_shared_reset, NULL, NULL, NULL);
    return mem ? (SfShared *)mem : NULL;
}

void sf_shared_close(SfShared *sh)
{
    if (!sh) return;
    GlueShared g = sf_desc(sh);
    glue_shared_close(&g);
}

int sf_shared_initialised(const SfShared *sh)
{
    if (!sh) return 0;
    GlueShared g = sf_desc(sh);
    return glue_shared_initialised(&g);
}

int sf_shared_read_params(const SfShared *sh, SfParamBlock *out)
{
    if (!sh || !out) return 0;
    GlueShared g = sf_desc(sh);
    return glue_shared_read_params(&g, out);
}

void sf_shared_write_params(SfShared *sh, const SfParamBlock *in)
{
    if (!sh || !in) return;
    GlueShared g = sf_desc(sh);
    glue_shared_write_params(&g, in);
}

int sf_shared_default_path_for(const char *media, char *buf, size_t n)
{
    const char *explicit_path = getenv("SPEECHFIT_SHARED");
    if (explicit_path && *explicit_path)
        return snprintf(buf, n, "%s", explicit_path) < (int)n ? 0 : -1;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) return -1;
    if (media && !strcmp(media, "mic"))
        return snprintf(buf, n, "%s/speechfit-%ld-mic.shared", runtime,
                        (long)getuid()) < (int)n ? 0 : -1;
    return snprintf(buf, n, "%s/speechfit-%ld.shared", runtime, (long)getuid()) < (int)n ? 0 : -1;
}

int sf_shared_default_path(char *buf, size_t n)
{
    return sf_shared_default_path_for("sink", buf, n);
}
