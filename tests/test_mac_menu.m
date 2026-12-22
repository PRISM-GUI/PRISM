// The macOS menu bar shim (src/backends/mac_menu.m) in a real application's menu bar.
#include "../src/backends/mac_menu.h"

#import <AppKit/AppKit.h>

static int failures = 0;
static size_t chosen_row = 0;   // row 0 is a title: never chosen

static void check(BOOL ok, const char* what) {
    if (ok) return;
    ++failures;
    fprintf(stderr, "FAILED: %s\n", what);
}

static void on_chosen(size_t row) { chosen_row = row; }

static NSEvent* command_key(NSString* key, unsigned short code) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:NSEventModifierFlagCommand
                           timestamp:0 windowNumber:0 context:nil characters:key charactersIgnoringModifiers:key
                           isARepeat:NO keyCode:code];
}

static void add_menu(NSMenu* bar, NSString* title, NSString* item, NSString* key) {
    NSMenuItem* opener = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    opener.submenu = [[NSMenu alloc] initWithTitle:title];
    [opener.submenu addItemWithTitle:item action:@selector(performClose:) keyEquivalent:key];
    [bar addItem:opener];
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSMenu* bar = [[NSMenu alloc] init];
        add_menu(bar, @"App", @"Quit", @"q");
        add_menu(bar, @"Window", @"Close", @"w");
        NSApp.mainMenu = bar;

        const prism_menu_row rows[] = {
            {0, "File", "", 0, false, true, false},
            {1, "Save", "s", PRISM_MENU_COMMAND, false, true, false},
            {1, "", "", 0, true, true, false},
            {1, "Close tab", "w", PRISM_MENU_COMMAND, false, false, true},
            {0, "View", "", 0, false, true, false},
            {1, "More", "", 0, false, true, false},
            {2, "Deep", "", 0, false, true, false},
        };
        prism_menu_bar_show(rows, 7, on_chosen);
        prism_menu_bar_show(rows, 7, on_chosen);   // in place of the first ones, not beside them

        check(bar.numberOfItems == 4, "two menus are added once");
        check([[bar itemAtIndex:1].submenu.title isEqualToString:@"File"], "after the application's menu");
        check([[bar itemAtIndex:3].submenu.title isEqualToString:@"Window"], "before Window");
        NSMenu* file = [bar itemAtIndex:1].submenu;
        check(file.numberOfItems == 3 && [file itemAtIndex:1].separatorItem, "a separator");
        NSMenuItem* close = [file itemAtIndex:2];
        check(!close.enabled && close.state == NSControlStateValueOn, "greyed and ticked");
        check([[bar itemAtIndex:3].submenu itemAtIndex:0].keyEquivalent.length == 0, "Window leaves Command+W to the app");

        NSMenu* more = [[bar itemAtIndex:2].submenu itemAtIndex:0].submenu;
        [more performActionForItemAtIndex:0];
        check(chosen_row == 6, "a submenu's item says which row it is");
        chosen_row = 0;
        check([[file itemAtIndex:0].keyEquivalent isEqualToString:@"s"], "the shortcut shows");
        [NSApp postEvent:command_key(@"s", 1) atStart:YES];
        NSEvent* press = [NSApp nextEventMatchingMask:NSEventMaskKeyDown untilDate:[NSDate dateWithTimeIntervalSinceNow:2]
                                               inMode:NSDefaultRunLoopMode dequeue:YES];
        check(press != nil, "the key press arrives");
        if (press) [NSApp sendEvent:press];
        check(chosen_row == 0, "but it is the window that acts on it");

        prism_menu_bar_show(NULL, 0, on_chosen);
        check(bar.numberOfItems == 2, "no menus: the system's stay");
    }
    return failures == 0 ? 0 : 1;
}
