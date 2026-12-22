#include "mac_menu.h"

#import <AppKit/AppKit.h>

@interface PrismMenuTarget : NSObject
@property(nonatomic) void (*chosen)(size_t row);
- (void)choose:(NSMenuItem*)item;
@end

// Whether AppKit runs the item for its shortcut, not for a click or Return in the open menu.
static BOOL from_shortcut(NSEvent* event) {
    if (event.type != NSEventTypeKeyDown) return NO;
    const NSEventModifierFlags held =
        NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption;
    NSString* key = event.charactersIgnoringModifiers;
    const unichar first = key.length > 0 ? [key characterAtIndex:0] : 0;
    return (event.modifierFlags & held) != 0 || (first >= NSF1FunctionKey && first <= NSF35FunctionKey);
}

@implementation PrismMenuTarget

// SDL gives the window every key before the menus see it, and PRISM has decided there (a focused
// text field keeps its Copy): a shortcut counted here too would act twice. Refusing the key in
// menuHasKeyEquivalent: is no way out, AppKit is known to run the item all the same.
- (void)choose:(NSMenuItem*)item {
    if (self.chosen && !from_shortcut(NSApp.currentEvent)) self.chosen((size_t)item.tag);
}

@end

static NSString* text_of(const char* utf8) {
    NSString* text = [NSString stringWithUTF8String:utf8];
    return text ? text : @"";   // nil: not UTF-8
}

static NSEventModifierFlags flags_of(unsigned modifiers) {
    NSEventModifierFlags flags = 0;
    if (modifiers & PRISM_MENU_COMMAND) flags |= NSEventModifierFlagCommand;
    if (modifiers & PRISM_MENU_CONTROL) flags |= NSEventModifierFlagControl;
    if (modifiers & PRISM_MENU_SHIFT) flags |= NSEventModifierFlagShift;
    if (modifiers & PRISM_MENU_OPTION) flags |= NSEventModifierFlagOption;
    return flags;
}

static NSMenu* new_menu(NSString* title) {
    NSMenu* menu = [[NSMenu alloc] initWithTitle:title];
    menu.autoenablesItems = NO;   // the app says what is greyed
    return menu;
}

static NSMenuItem* new_item(const prism_menu_row* row, size_t index, PrismMenuTarget* target) {
    if (row->separator) return [NSMenuItem separatorItem];
    NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:text_of(row->title)
                                                  action:@selector(choose:)
                                           keyEquivalent:text_of(row->key)];
    item.keyEquivalentModifierMask = flags_of(row->modifiers);
    item.target = target;
    item.tag = (NSInteger)index;
    item.enabled = row->enabled;
    item.state = row->checked ? NSControlStateValueOn : NSControlStateValueOff;
    return item;
}

// SDL's own menus act on some keys besides the window (Command+W closes it): not on one that an
// item of the app shows.
static void release_key(NSMenu* menu, NSMenuItem* ours) {
    for (NSMenuItem* item in menu.itemArray) {
        if (item.submenu) release_key(item.submenu, ours);
        if (item.keyEquivalent.length > 0 && [item.keyEquivalent isEqualToString:ours.keyEquivalent]
            && item.keyEquivalentModifierMask == ours.keyEquivalentModifierMask)
            item.keyEquivalent = @"";
    }
}

void prism_menu_bar_show(const prism_menu_row* rows, size_t count, void (*chosen)(size_t row)) {
    @autoreleasepool {
        static PrismMenuTarget* target;
        static NSMutableArray<NSMenuItem*>* ours;
        NSMenu* bar = NSApp.mainMenu;
        if (!bar) return;
        if (!target) target = [[PrismMenuTarget alloc] init];
        target.chosen = chosen;
        for (NSMenuItem* item in ours)
            if (item.menu == bar) [bar removeItem:item];
        ours = [NSMutableArray array];

        NSInteger place = bar.numberOfItems > 0 ? 1 : 0;   // after the application's menu
        NSMutableArray<NSMenuItem*>* above = [NSMutableArray array];   // the last item of each level
        for (size_t i = 0; i < count; ++i) {
            const NSUInteger level = (NSUInteger)rows[i].level;
            if (level > above.count) continue;   // no row to be under
            NSMenuItem* item = new_item(&rows[i], i, target);
            if (level == 0) {
                item.submenu = new_menu(item.title);
                [ours addObject:item];
            } else {
                NSMenuItem* opener = above[level - 1];
                if (!opener.submenu) opener.submenu = new_menu(opener.title);
                if (item.keyEquivalent.length > 0) release_key(bar, item);
                [opener.submenu addItem:item];
            }
            [above removeObjectsInRange:NSMakeRange(level, above.count - level)];
            [above addObject:item];
        }
        for (NSMenuItem* item in ours) [bar insertItem:item atIndex:place++];
    }
}
