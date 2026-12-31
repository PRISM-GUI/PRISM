#import <AppKit/AppKit.h>

#include "mac_clipboard.h"

void prism_clipboard_file_paths(void (*add)(const char* path, void* user), void* user) {
    NSArray<NSURL*>* urls = [[NSPasteboard generalPasteboard] readObjectsForClasses:@[ [NSURL class] ]
                                                                            options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    for (NSURL* url in urls) {
        const char* path = url.fileSystemRepresentation;
        if (path) add(path, user);
    }
}
