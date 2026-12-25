#include "adobe_host_window.hpp"

#import <Cocoa/Cocoa.h>

#include <dlfcn.h>

#include <atomic>
#include <cstdlib>

namespace host_window {

namespace {

void* g_module = nullptr;

// On the main thread, now; it may be in a modal window's loop, so not through the main queue.
void on_main(void (^work)(void)) {
    if ([NSThread isMainThread]) return work();
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
        work();
        dispatch_semaphore_signal(done);
    });
    CFRunLoopWakeUp(CFRunLoopGetMain());
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
}

NSView* part_of(NSView* view, NSString* name) {
    if ([[view identifier] isEqualToString:name]) return view;
    for (NSView* v in [view subviews])
        if (NSView* found = part_of(v, name)) return found;
    return nil;
}
NSView* part_of(Window w, Part p) {
    NSString* name = p == Part::note ? @"note" : p == Part::edit ? @"edit" : p == Part::ok ? @"ok" : @"cancel";   // adobe_ui_mac.mm
    return part_of([(__bridge NSWindow*)w contentView], name);
}

// A modal window's loop looks whether it was stopped after an event, and a press made here is none.
void wake() {
    [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
                                     windowNumber:0 context:nil subtype:0 data1:0 data2:0]
             atStart:NO];
}

}  // namespace

void start() {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
}

void* load(const std::string& plugin, const char* symbol) {
    start();
    g_module = dlopen(plugin.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!g_module) NSLog(@"%s", dlerror());
    return g_module ? dlsym(g_module, symbol) : nullptr;
}
void unload() {
    if (g_module) dlclose(g_module);
    g_module = nullptr;
}
void environment(const std::string& name, const std::string& value) {
    if (value.empty()) unsetenv(name.c_str());
    else setenv(name.c_str(), value.c_str(), 1);
}

Window find(const std::string& name) {
    __block Window found = nullptr;
    const std::string n = name;
    on_main(^{
        for (NSWindow* w in [NSApp windows])
            if ([w isVisible] && [[w identifier] isEqualToString:[NSString stringWithUTF8String:n.c_str()]]) found = (__bridge Window)w;
    });
    return found;
}
bool visible(Window w) {
    __block bool yes = false;
    on_main(^{
        yes = [(__bridge NSWindow*)w isVisible];
    });
    return yes;
}
std::string text(Window w, Part part) {
    __block std::string s;
    on_main(^{
        NSView* v = part_of(w, part);
        NSString* t = [v isKindOfClass:[NSTextView class]] ? [(NSTextView*)v string]
                      : [v isKindOfClass:[NSButton class]] ? [(NSButton*)v title]
                                                           : [(NSTextField*)v stringValue];
        s = t ? [t UTF8String] : "";
    });
    return s;
}
void type(Window w, const std::string& t) {
    const std::string s = t;
    on_main(^{
        [(NSTextView*)part_of(w, Part::edit) setString:[NSString stringWithUTF8String:s.c_str()]];
    });
}
void click(Window w, Part button) {
    on_main(^{
        [(NSButton*)part_of(w, button) performClick:nil];
        wake();
    });
    if ([NSThread isMainThread]) pause(300);   // Cancel's answer comes from the plug-in's queue
}
void escape(Window w) {
    on_main(^{   // what the key does in a text
        [(NSTextView*)part_of(w, Part::edit) doCommandBySelector:@selector(cancelOperation:)];
        wake();
    });
}

void pause(int ms) {
    NSDate* until = [NSDate dateWithTimeIntervalSinceNow:ms / 1000.0];
    while ([until timeIntervalSinceNow] > 0) {
        @autoreleasepool {
            NSEvent* e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
            if (e) [NSApp sendEvent:e];
        }
    }
}
void join(std::thread t) {
    std::atomic<bool> done{false};
    std::thread waiter([&] { t.join(), done = true; });
    while (!done) pause(20);
    waiter.join();
}

}  // namespace host_window
