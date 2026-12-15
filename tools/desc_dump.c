/* tools/desc_dump.c - print a LADSPA descriptor's raw port tables */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/ladspa_min.h"

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: desc_dump plugin.so [index]\n"); return 2; }
    int idx = argc > 2 ? atoi(argv[2]) : 0;
    void *h = dlopen(argv[1], RTLD_NOW);
    if (!h) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    const LADSPA_Descriptor *(*fn)(unsigned long) =
        (const LADSPA_Descriptor *(*)(unsigned long))dlsym(h, "ladspa_descriptor");
    const LADSPA_Descriptor *d = fn ? fn((unsigned long)idx) : NULL;
    if (!d) { fprintf(stderr, "no descriptor\n"); return 1; }
    printf("sizeof(PortDescriptor)=%zu sizeof(Hint)=%zu\n",
           sizeof(LADSPA_PortDescriptor), sizeof(LADSPA_PortRangeHint));
    printf("label=%s count=%d ptrs: desc=%p names=%p hints=%p\n", d->Label,
           (int)d->PortCount, (const void *)d->PortDescriptors,
           (const void *)d->PortNames, (const void *)d->PortRangeHints);
    for (int i = 0; i < d->PortCount; i++) {
        unsigned long pd = d->PortDescriptors[i];
        printf("%2d  pd=0x%02lx %s %s %-18s lo=%g hi=%g hint=0x%lx\n", i, pd,
               (pd & 0x1) ? "in " : "   ",
               (pd & 0x8) ? "AUDIO" : ((pd & 0x4) ? "CTRL " : "?????"),
               d->PortNames ? (d->PortNames[i] ? d->PortNames[i] : "(null)") : "(none)",
               (double)d->PortRangeHints[i].LowerBound,
               (double)d->PortRangeHints[i].UpperBound,
               (unsigned long)d->PortRangeHints[i].HintDescriptor);
    }
    return 0;
}
