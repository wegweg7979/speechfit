/* Shared-file lifecycle for speechfit: the six file states the glue must handle.
 *
 *  1. missing + create=0        -> NULL, no file created
 *  2. fresh + create=1          -> reset, magic/schema set, uninitialised, roundtrip works
 *  3. short new-schema file     -> extended to the mapping size and accepted
 *  4. corrupt file + create=1   -> backed up (.bak.*) and reset
 *  5. corrupt file + create=0   -> NULL, file untouched, no backup
 *  6. compatible file + create=0-> accepted, initialised, params preserved
 * and the reserved legacy magic never triggers a migration.
 */
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/speechfit_shared.h"

#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

static int write_bytes(const char *path, const void *data, size_t n)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    ssize_t w = write(fd, data, n);
    close(fd);
    return w == (ssize_t)n ? 0 : -1;
}

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static int count_backups(const char *path)
{
    char pat[700];
    snprintf(pat, sizeof(pat), "%s.bak.*", path);
    glob_t g;
    int n = (glob(pat, 0, NULL, &g) == 0) ? (int)g.gl_pathc : 0;
    if (g.gl_pathc) globfree(&g);
    return n;
}

static void rm_lock(const char *path)
{
    char lock[600];
    snprintf(lock, sizeof(lock), "%s.lock", path);
    unlink(lock);
}

int main(void)
{
    int checks = 0, failures = 0;
    char dir[] = "/tmp/sf-life-XXXXXX";
    if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
    char p_missing[512], p_fresh[512], p_short[512], p_corrupt[512], p_ro[512], p_good[512], p_legacy[512];
    snprintf(p_missing, sizeof(p_missing), "%s/missing.shared", dir);
    snprintf(p_fresh,   sizeof(p_fresh),   "%s/fresh.shared", dir);
    snprintf(p_short,   sizeof(p_short),   "%s/short.shared", dir);
    snprintf(p_corrupt, sizeof(p_corrupt), "%s/corrupt.shared", dir);
    snprintf(p_ro,      sizeof(p_ro),      "%s/ro.shared", dir);
    snprintf(p_good,    sizeof(p_good),    "%s/good.shared", dir);
    snprintf(p_legacy,  sizeof(p_legacy),  "%s/legacy.shared", dir);

    /* 1. missing + create=0: NULL and nothing created. */
    SfShared *sh = sf_shared_open(p_missing, 0);
    CHECK(sh == NULL, "create=0 on a missing file returned a mapping");
    CHECK(file_size(p_missing) < 0, "create=0 created the file");

    /* 2. fresh + create=1: reset and usable. */
    sh = sf_shared_open(p_fresh, 1);
    CHECK(sh != NULL, "fresh create=1 returned NULL");
    if (sh) {
        CHECK(sh->magic == SF_SHARED_MAGIC, "fresh magic %x", sh->magic);
        CHECK(sh->schema == SF_SCHEMA, "fresh schema %u", sh->schema);
        CHECK(!sf_shared_initialised(sh), "a fresh file must not read as initialised");
        SfParamBlock in, out;
        memset(&in, 0, sizeof(in));
        for (int i = 0; i < SF_PARAM_COUNT; i++) in.v[i] = (float)(i + 1) * 1.5f;
        sf_shared_write_params(sh, &in);
        CHECK(sf_shared_initialised(sh), "written file must read as initialised");
        memset(&out, 0, sizeof(out));
        CHECK(sf_shared_read_params(sh, &out), "read after write failed");
        CHECK(memcmp(&in, &out, sizeof(in)) == 0, "params did not round-trip");
        sf_shared_close(sh);
    }

    /* 3. short new-schema file: create=0 refuses it without touching it;
     *    create=1 extends it to the full mapping and accepts it. */
    {
        char hdr[128];
        memset(hdr, 0, sizeof(hdr));
        memcpy(hdr, &(uint32_t){SF_SHARED_MAGIC}, 4);
        memcpy(hdr + offsetof(SfShared, schema), &(uint32_t){SF_SCHEMA}, 4);
        CHECK(write_bytes(p_short, hdr, sizeof(hdr)) == 0, "write short file");
        sh = sf_shared_open(p_short, 0);
        CHECK(sh == NULL, "create=0 accepted a short file (mapping past EOF would SIGBUS)");
        CHECK(file_size(p_short) == (long)sizeof(hdr),
              "create=0 extended the short file (%ld)", file_size(p_short));
        sh = sf_shared_open(p_short, 1);
        CHECK(sh != NULL, "short valid header was rejected by create=1");
        CHECK(file_size(p_short) >= (long)SF_SHARED_SIZE, "short file not extended (%ld)", file_size(p_short));
        if (sh) sf_shared_close(sh);
    }

    /* 4. corrupt file + create=1: backed up, then reset. */
    {
        char junk[4096];
        memset(junk, 0xAB, sizeof(junk));
        CHECK(write_bytes(p_corrupt, junk, sizeof(junk)) == 0, "write corrupt file");
        const int b0 = count_backups(p_corrupt);
        sh = sf_shared_open(p_corrupt, 1);
        CHECK(sh != NULL, "corrupt file was not recovered");
        CHECK(count_backups(p_corrupt) == b0 + 1, "corrupt file was not backed up (%d -> %d)",
              b0, count_backups(p_corrupt));
        if (sh) {
            CHECK(sh->magic == SF_SHARED_MAGIC && sh->schema == SF_SCHEMA, "recovered header wrong");
            CHECK(!sf_shared_initialised(sh), "recovered file must start uninitialised");
            sf_shared_close(sh);
        }
    }

    /* 5. corrupt file + create=0: NULL, no backup, content untouched (the glue
     *    extends the mapping to full size, as it does for any short file). */
    {
        char junk[4096];
        memset(junk, 0xCD, sizeof(junk));
        CHECK(write_bytes(p_ro, junk, sizeof(junk)) == 0, "write ro corrupt file");
        const int b0 = count_backups(p_ro);
        sh = sf_shared_open(p_ro, 0);
        CHECK(sh == NULL, "create=0 accepted a corrupt file");
        char head[16];
        int rfd = open(p_ro, O_RDONLY);
        ssize_t got = rfd >= 0 ? read(rfd, head, sizeof(head)) : -1;
        if (rfd >= 0) close(rfd);
        CHECK(got == (ssize_t)sizeof(head) && (unsigned char)head[0] == 0xCD
              && (unsigned char)head[15] == 0xCD, "create=0 modified the corrupt file content");
        CHECK(file_size(p_ro) == (long)sizeof(junk), "create=0 changed the corrupt file size (%ld)", file_size(p_ro));
        CHECK(count_backups(p_ro) == b0, "create=0 made a backup");
    }

    /* 6. compatible file + create=0: accepted, params preserved. */
    {
        SfParamBlock in;
        memset(&in, 0, sizeof(in));
        for (int i = 0; i < SF_PARAM_COUNT; i++) in.v[i] = 100.0f + (float)i;
        sh = sf_shared_open(p_good, 1);
        CHECK(sh != NULL, "could not create good file");
        if (sh) { sf_shared_write_params(sh, &in); sf_shared_close(sh); }
        sh = sf_shared_open(p_good, 0);
        CHECK(sh != NULL, "reopen create=0 failed");
        if (sh) {
            CHECK(sf_shared_initialised(sh), "reopened file not initialised");
            SfParamBlock out;
            memset(&out, 0, sizeof(out));
            CHECK(sf_shared_read_params(sh, &out), "reopen read failed");
            CHECK(memcmp(&in, &out, sizeof(in)) == 0, "params lost across reopen");
            sf_shared_close(sh);
        }
    }

    /* Reserved legacy magic: never migrated, treated like any corrupt file. */
    {
        char buf[4096];
        memset(buf, 0, sizeof(buf));
        memcpy(buf, &(uint32_t){0x53465330u}, 4); /* "SFS0" */
        CHECK(write_bytes(p_legacy, buf, sizeof(buf)) == 0, "write legacy-magic file");
        const int b0 = count_backups(p_legacy);
        sh = sf_shared_open(p_legacy, 1);
        CHECK(sh != NULL, "legacy-magic file not recovered");
        CHECK(count_backups(p_legacy) == b0 + 1, "legacy-magic file was migrated instead of backed up/reset");
        if (sh) { CHECK(sh->magic == SF_SHARED_MAGIC, "legacy-magic reset left wrong magic"); sf_shared_close(sh); }
    }

    rm_lock(p_missing); rm_lock(p_fresh); rm_lock(p_short); rm_lock(p_corrupt); rm_lock(p_ro);
    rm_lock(p_good); rm_lock(p_legacy);
    unlink(p_missing); unlink(p_fresh); unlink(p_short); unlink(p_corrupt);
    unlink(p_ro); unlink(p_good); unlink(p_legacy);
    /* remove any backups in the temp dir */
    char pat[600];
    snprintf(pat, sizeof(pat), "%s/*.bak.*", dir);
    glob_t g;
    if (glob(pat, 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) unlink(g.gl_pathv[i]);
        globfree(&g);
    }
    rmdir(dir);

    if (failures) { fprintf(stderr, "%d/%d checks failed\n", failures, checks); return 1; }
    printf("PASS shared-file lifecycle (%d checks)\n", checks);
    return 0;
}
