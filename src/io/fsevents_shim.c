// The FSEvents calls of the macOS FileWatcher backend (src/io/file_watcher_fsevents.cpp), in C:
// Apple's CoreServices and dispatch headers want Apple clang (blocks), while PRISM's C++ may be
// built with GCC on macOS (pyproject.toml). The C++ side sees fsevents_shim.h only.
#include "fsevents_shim.h"

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <stdlib.h>

struct prism_fsevents {
    FSEventStreamRef stream;
    dispatch_queue_t queue;
    prism_fsevents_callback callback;
    void* context;
};

static unsigned shim_flags(FSEventStreamEventFlags f) {
    unsigned out = 0;
    if (f & kFSEventStreamEventFlagItemCreated) out |= PRISM_FSE_CREATED;
    if (f & kFSEventStreamEventFlagItemRemoved) out |= PRISM_FSE_REMOVED;
    if (f & kFSEventStreamEventFlagItemRenamed) out |= PRISM_FSE_RENAMED;
    if (f & kFSEventStreamEventFlagItemModified) out |= PRISM_FSE_MODIFIED;   // not InodeMetaMod: permissions
    if (f & kFSEventStreamEventFlagItemIsDir) out |= PRISM_FSE_FOLDER;
    if (f & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
             kFSEventStreamEventFlagKernelDropped | kFSEventStreamEventFlagRootChanged))
        out |= PRISM_FSE_RESCAN;
    return out;
}

static void on_events(ConstFSEventStreamRef stream, void* info, size_t count, void* paths,
                      const FSEventStreamEventFlags flags[], const FSEventStreamEventId ids[]) {
    (void)stream;
    (void)ids;
    struct prism_fsevents* self = (struct prism_fsevents*)info;
    char** names = (char**)paths;
    for (size_t i = 0; i < count; ++i) self->callback(self->context, names[i], shim_flags(flags[i]));
}

static CFArrayRef path_array(const char* const* paths, int count) {
    CFMutableArrayRef array = CFArrayCreateMutable(NULL, count, &kCFTypeArrayCallBacks);
    for (int i = 0; i < count; ++i) {
        CFStringRef s = CFStringCreateWithCString(NULL, paths[i], kCFStringEncodingUTF8);
        if (s) {
            CFArrayAppendValue(array, s);
            CFRelease(s);
        }
    }
    return array;
}

struct prism_fsevents* prism_fsevents_start(const char* root, double latency, const char* const* excluded,
                                            int excluded_count, prism_fsevents_callback callback,
                                            void* context) {
    struct prism_fsevents* self = calloc(1, sizeof *self);
    if (!self) return NULL;
    self->callback = callback;
    self->context = context;
    FSEventStreamContext ctx = {0, self, NULL, NULL, NULL};
    CFArrayRef roots = path_array(&root, 1);
    // No kFSEventStreamCreateFlagNoDefer: it delivers a burst's first event alone, at once. A removed
    // folder's first event is then a file inside it, while the folder still exists, and it cannot be
    // folded into the folder's removal. Waiting the latency gets the whole burst in one batch.
    self->stream = FSEventStreamCreate(NULL, on_events, &ctx, roots, kFSEventStreamEventIdSinceNow, latency,
                                       kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagWatchRoot);
    CFRelease(roots);
    if (!self->stream) {
        free(self);
        return NULL;
    }
    if (excluded_count > 0) {
        CFArrayRef skip = path_array(excluded, excluded_count > 8 ? 8 : excluded_count);   // its limit
        FSEventStreamSetExclusionPaths(self->stream, skip);
        CFRelease(skip);
    }
    self->queue = dispatch_queue_create("prism.file_watcher", DISPATCH_QUEUE_SERIAL);
    FSEventStreamSetDispatchQueue(self->stream, self->queue);
    if (!FSEventStreamStart(self->stream)) {
        prism_fsevents_stop(self);
        return NULL;
    }
    return self;
}

static void nothing(void* unused) { (void)unused; }

void prism_fsevents_stop(struct prism_fsevents* self) {
    if (!self) return;
    FSEventStreamStop(self->stream);
    FSEventStreamInvalidate(self->stream);
    FSEventStreamRelease(self->stream);
    dispatch_sync_f(self->queue, NULL, nothing);   // a callback in flight has returned
    dispatch_release(self->queue);
    free(self);
}
