// The files on the macOS pasteboard, for sdl_clipboard.cpp: plain C, so that GCC can include it (the AppKit calls
// are in mac_clipboard.m, built with Apple clang). Main thread only.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Calls `add` with the path of each file URL on the general pasteboard (public.file-url, NSFilenamesPboardType),
// in order. None: no call.
void prism_clipboard_file_paths(void (*add)(const char* path, void* user), void* user);

#ifdef __cplusplus
}
#endif
