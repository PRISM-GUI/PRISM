// What Finder's Copy leaves on the pasteboard, read back as paths: a file address, which may be a file reference
// (file:///.file/id=...), and the file's shown name as text, which has neither its folder nor, often, its extension.
#import <AppKit/AppKit.h>

#include "../src/backends/mac_clipboard.h"

static void keep(const char* path, void* user) {
    [(__bridge NSMutableArray<NSString*>*)user addObject:@(path)];
}

static NSArray<NSString*>* paths(void) {
    NSMutableArray<NSString*>* found = [NSMutableArray array];
    prism_clipboard_file_paths(keep, (__bridge void*)found);
    return found;
}

static int check(NSString* what, NSArray<NSString*>* got, NSArray<NSString*>* wanted) {
    if ([got isEqualToArray:wanted]) return 0;
    NSLog(@"%@: got %@, not %@", what, got, wanted);
    return 1;
}

static void copy_as_finder(NSURL* url, NSString* shown) {
    NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
    [item setString:url.absoluteString forType:NSPasteboardTypeFileURL];
    [item setString:shown forType:NSPasteboardTypeString];
    NSPasteboard* board = [NSPasteboard generalPasteboard];
    [board clearContents];
    [board writeObjects:@[ item ]];
}

int main(void) {
    @autoreleasepool {
        NSString* folder = [[NSTemporaryDirectory() stringByResolvingSymlinksInPath] stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        [NSFileManager.defaultManager createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil];
        NSString* file = [folder stringByAppendingPathComponent:@"my notes.pdf"];
        [@"x" writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil];
        NSURL* url = [NSURL fileURLWithPath:file];

        int failed = 0;
        copy_as_finder(url, @"my notes");
        failed += check(@"a file", paths(), @[ file ]);
        NSURL* reference = [url fileReferenceURL];
        copy_as_finder(reference, @"my notes");
        failed += check(@"a file reference", [paths() valueForKey:@"stringByResolvingSymlinksInPath"], @[ file ]);

        NSPasteboard* board = [NSPasteboard generalPasteboard];
        [board clearContents];
        [board setString:@"only words" forType:NSPasteboardTypeString];
        failed += check(@"a text", paths(), @[]);

        [board clearContents];
        [NSFileManager.defaultManager removeItemAtPath:folder error:nil];
        return failed;
    }
}
