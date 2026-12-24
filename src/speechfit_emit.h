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

/* Writes the filter-chain config for `p` (media is "sink" or "mic") to `out`.
 * `target` is the playback sink (sink media) or the microphone to attach to (mic
 * media). `input` selects the sink chain's input: NULL/""/"system" presents
 * the speechfit.sink virtual sink; anything else is a source node.name the
 * capture stream taps (target.object). A name ending in ".monitor" is a Pulse
 * sink monitor, which is emitted as the native shape WirePlumber links without
 * the Pulse layer — the ".monitor" suffix is stripped, the sink itself becomes
 * target.object and stream.capture.sink = true turns the link into a tap (the
 * "<sink>.monitor" node only exists inside pipewire-pulse). In mic media a
 * non-empty `input` overrides `target` as the capture's microphone. */
void sf_emit_conf(FILE *out, const char *media, const Preset *p, const char *plugin,
                  const char *target, const char *input);

#endif
