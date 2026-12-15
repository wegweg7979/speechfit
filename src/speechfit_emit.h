/* src/speechfit_emit.h - the PipeWire filter-chain config generator.
 *
 * Kept out of speechfit_cli.c so tools can call it: the config this writes is the
 * one that decides what the chain runs, and a tool that generates it here can check
 * every control against the preset table without starting PipeWire (tools/emit_check).
 */
#ifndef SPEECHFIT_EMIT_H
#define SPEECHFIT_EMIT_H

#include <stdio.h>

#include "speechfit_presets.h"

/* Writes the filter-chain config for `p` (media is "sink" or "mic") to `out`. */
void sf_emit_conf(FILE *out, const char *media, const Preset *p, const char *plugin,
                  const char *target);

#endif
