#pragma once

// A C interface to FSEvents for src/io/file_watcher_fsevents.cpp (see fsevents_shim.c for why C).

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PRISM_FSE_CREATED = 1u << 0,
    PRISM_FSE_REMOVED = 1u << 1,
    PRISM_FSE_RENAMED = 1u << 2,
    PRISM_FSE_MODIFIED = 1u << 3,
    PRISM_FSE_FOLDER = 1u << 4,
    PRISM_FSE_RESCAN = 1u << 5,   // events lost under this path: read it again
};

// Called on the stream's own serial queue, once per event.
typedef void (*prism_fsevents_callback)(void* context, const char* path, unsigned flags);

struct prism_fsevents;

// Watches the tree at `root` (excluding up to eight `excluded` folders); NULL if FSEvents refused.
struct prism_fsevents* prism_fsevents_start(const char* root, double latency, const char* const* excluded,
                                            int excluded_count, prism_fsevents_callback callback,
                                            void* context);
// Stops it; when this returns, no callback runs any more.
void prism_fsevents_stop(struct prism_fsevents* stream);

#ifdef __cplusplus
}
#endif
