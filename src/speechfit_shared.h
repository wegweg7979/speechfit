/* speechfit_shared.h - the one definition of the GUI/CLI <-> plugin live state.
 *
 * LADSPA control ports are static at instance time and the chain config is only
 * read at daemon start, so changing a setting through the ports requires a
 * PipeWire restart (which drops every playing stream). The live parameters ride
 * this mmap'd file instead:
 *   - `speechfit --preset NAME --live` (or any writer) stores the 18 parameters
 *     in control-port order under `seq` (seqlock, via glue_shared);
 *   - the plugin reads them on the next audio block and applies them without a
 *     restart. On activate the plugin takes the control ports as the baseline
 *     and only switches to shared values written after that, so a stale file
 *     can never override the config a chain just started with.
 *
 * The meter file (SfMeter, in speechfit_dsp.h) stays separate and per chain
 * class: it is what the plugin publishes, this is what the GUI writes.
 */
#ifndef SPEECHFIT_SHARED_H
#define SPEECHFIT_SHARED_H

#include <stddef.h>
#include <stdint.h>

#define SF_PARAM_COUNT  18   /* hpf..ceiling, the control ports before Bypass */
#define SF_SHARED_MAGIC 0x53465331u /* "SFS1" */
#define SF_SCHEMA       1u
#define SF_SHARED_SIZE  (1u * 1024u * 1024u)

/* The seqlock region: the 18 effect parameters in control-port order
 * (hpf, mud, pres_hz, pres_db, clar, deess_max, deess_thresh, comp_thresh,
 *  comp_ratio, comp_attack, comp_release, comp_release_tail, comp_makeup,
 *  comp_knee, gate_thresh, gate_ratio, gate_floor, lim_ceiling). */
typedef struct {
    float v[SF_PARAM_COUNT];
} SfParamBlock;

typedef struct {
    unsigned int magic;
    int fs;
    uint32_t schema;

    volatile unsigned int seq;
    float params[SF_PARAM_COUNT];   /* SF_PARAM_COUNT floats == SfParamBlock */
    volatile unsigned int pseq;
    int running;
} SfShared;

#ifdef __cplusplus
extern "C" {
#endif

/* Default path: $SPEECHFIT_SHARED if set, else $XDG_RUNTIME_DIR/speechfit-<uid>.shared. */
int sf_shared_default_path(char *buf, size_t n);

/* Media-specific default path. The sink chain keeps the legacy name above;
 * the mic chain gets speechfit-<uid>-mic.shared. One shared file for both
 * chains meant a preset published for the output also retuned the mic (and
 * vice versa), and the mic's config then disagreed with it at the next
 * restart. $SPEECHFIT_SHARED still overrides both (tests point it at a
 * scratch file). `media` is "mic" or anything else (sink). */
int sf_shared_default_path_for(const char *media, char *buf, size_t n);

/* Map the file (1 MiB). create=1 creates/recovers it when missing or corrupt. */
SfShared *sf_shared_open(const char *path, int create);
void sf_shared_close(SfShared *sh);

/* 1 once a writer stored parameters (seq != 0). */
int sf_shared_initialised(const SfShared *sh);

/* seqlock read/write of the parameter block. read returns 1 on a consistent
 * snapshot, 0 if the writer was active or the file is uninitialised/invalid. */
int  sf_shared_read_params(const SfShared *sh, SfParamBlock *out);
void sf_shared_write_params(SfShared *sh, const SfParamBlock *in);

#ifdef __cplusplus
}
#endif
#endif
