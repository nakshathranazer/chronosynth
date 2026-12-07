// Fallback entry for the chronosynth_host target when no generated object
// is linked.  Running tools/relink_host.sh swaps this for the real one.
#include <cstdio>
extern "C" int chronosynth_generated_entry(int, char**) {
    std::fprintf(stderr,
        "chronosynth_host: STUB entry — no generated object linked.\n"
        "  Run tools/relink_host.sh after ctest -R test_x86_object_codegen.\n");
    return 0;
}
