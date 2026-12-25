// AI fill's windows in After Effects and Premiere Pro on a Mac (25 Dec 2026): what adobe_ui_win.cpp is on Windows, in
// AppKit. Every text is UTF-8 outside and NSString here.
//
// AppKit belongs to the host's main thread, so both windows live there. The prompt's window is modal to the host. The
// progress window has no thread of its own to live on, as it has on Windows; it asks for the fill's state on a queue
// (that reads files) and only writes the answer on the main thread. It never calls the host.
//
// The host keeps an Objective-C image for as long as it runs, and class names are one space for every plug-in in it:
// hence the FXTDRudra names.
#include "adobe_ui_win.hpp"

#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <exception>
#include <string>
#include <utility>

#if !__has_feature(objc_arc)
#error "adobe_ui_mac.mm is built with -fobjc-arc (adobe/CMakeLists.txt)"
#endif

namespace {

NSString* ns(const std::string& s) {
    NSString* t = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding];
    if (!t) t = [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSISOLatin1StringEncoding];
    return t ? t : @"";
}
std::string utf8(NSString* s) {
    const char* p = [s UTF8String];
    return p ? p : "";
}

// Now, on the main thread; the hosts call an effect's controls there already.
void on_main(void (^work)(void)) {
    if ([NSThread isMainThread]) work();
    else dispatch_sync(dispatch_get_main_queue(), work);
}
// Soon, on the main thread, also while a modal window is up (the main queue may be waiting for that one to end).
void later_on_main(void (^work)(void)) {
    CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, work);
    CFRunLoopWakeUp(CFRunLoopGetMain());
}

NSTextField* note_label(NSRect frame, NSString* text) {
    NSTextField* t = [[NSTextField alloc] initWithFrame:frame];
    [t setEditable:NO];
    [t setSelectable:NO];
    [t setBordered:NO];
    [t setDrawsBackground:NO];
    [t setFont:[NSFont systemFontOfSize:[NSFont smallSystemFontSize] + 1]];
    [[t cell] setWraps:YES];
    [t setStringValue:text];
    [t setIdentifier:@"note"];   // the tests find the parts by these
    return t;
}
NSButton* push_button(NSRect frame, NSString* title, NSString* name, id target, SEL action) {
    NSButton* b = [[NSButton alloc] initWithFrame:frame];
    [b setBezelStyle:NSBezelStyleRounded];
    [b setTitle:title];
    [b setIdentifier:name];
    [b setTarget:target];
    [b setAction:action];
    return b;
}

}  // namespace

// ---- the prompt's window ----

// Copy, paste and the rest are asked of the text itself: in a host the menu bar's Edit commands are the host's own.
@interface FXTDRudraPromptText : NSTextView
@end

@implementation FXTDRudraPromptText
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    const NSEventModifierFlags keys = NSEventModifierFlagCommand | NSEventModifierFlagOption | NSEventModifierFlagControl | NSEventModifierFlagShift;
    if (([event modifierFlags] & keys) == NSEventModifierFlagCommand && [[self window] firstResponder] == self) {
        // Both spellings: with an Arabic layout one of them is the Arabic letter.
        for (NSString* key in @[ [event characters] ?: @"", [event charactersIgnoringModifiers] ?: @"" ]) {
            if ([key isEqualToString:@"v"]) return [self pasteAsPlainText:nil], YES;
            if ([key isEqualToString:@"c"]) return [self copy:nil], YES;
            if ([key isEqualToString:@"x"]) return [self cut:nil], YES;
            if ([key isEqualToString:@"a"]) return [self selectAll:nil], YES;
            if ([key isEqualToString:@"z"]) return [[self undoManager] undo], YES;
        }
    }
    return [super performKeyEquivalent:event];
}
@end

@interface FXTDRudraPrompt : NSObject <NSWindowDelegate, NSTextViewDelegate>
@property(strong) NSUndoManager* undo;
- (void)ok:(id)sender;
- (void)cancel:(id)sender;
@end

@implementation FXTDRudraPrompt
- (void)ok:(id)sender {
    [NSApp stopModalWithCode:1];
}
- (void)cancel:(id)sender {
    [NSApp stopModalWithCode:0];
}
- (BOOL)windowShouldClose:(NSWindow*)sender {
    [NSApp stopModalWithCode:0];
    return NO;   // edit_prompt takes it down
}
- (NSUndoManager*)undoManagerForTextView:(NSTextView*)view {   // not the host's
    if (![self undo]) [self setUndo:[[NSUndoManager alloc] init]];
    return [self undo];
}
// Return is OK, in the text as well: a prompt is one line. Escape is Cancel, Tab goes to the buttons.
- (BOOL)textView:(NSTextView*)view doCommandBySelector:(SEL)command {
    if (command == @selector(insertNewline:)) return [self ok:nil], YES;
    if (command == @selector(cancelOperation:)) return [self cancel:nil], YES;
    if (command == @selector(insertTab:)) return [[view window] selectNextKeyView:nil], YES;
    return NO;
}
@end

namespace {

bool edit_prompt(std::string& text, const std::string& note) {
    const CGFloat w = 520, h = 262, pad = 16, bw = 96, bh = 32, nh = 66;
    FXTDRudraPrompt* box = [[FXTDRudraPrompt alloc] init];
    NSPanel* panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, w, h)
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    [panel setReleasedWhenClosed:NO];
    [panel setTitle:@"RUDRA AI fill: Prompt"];
    [panel setIdentifier:@"FXTD.RUDRA.Prompt"];
    [panel setDelegate:box];
    NSView* view = [panel contentView];
    [view addSubview:note_label(NSMakeRect(pad, h - pad - nh, w - 2 * pad, nh), ns(note))];
    const NSRect area = NSMakeRect(pad, 2 * pad + bh - 6, w - 2 * pad, h - 4 * pad - nh - bh + 12);
    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:area];
    [scroll setBorderType:NSBezelBorder];
    [scroll setHasVerticalScroller:YES];
    const NSSize inside = [scroll contentSize];
    FXTDRudraPromptText* edit = [[FXTDRudraPromptText alloc] initWithFrame:NSMakeRect(0, 0, inside.width, inside.height)];
    [edit setRichText:NO];
    [edit setImportsGraphics:NO];
    [edit setAllowsUndo:YES];
    [edit setAutomaticQuoteSubstitutionEnabled:NO];   // the prompt goes to the model as it was typed
    [edit setAutomaticDashSubstitutionEnabled:NO];
    [edit setAutomaticTextReplacementEnabled:NO];
    [edit setFont:[NSFont systemFontOfSize:[NSFont systemFontSize]]];
    [edit setVerticallyResizable:YES];
    [edit setHorizontallyResizable:NO];
    [edit setMaxSize:NSMakeSize(1.0e7, 1.0e7)];
    [[edit textContainer] setWidthTracksTextView:YES];
    [edit setIdentifier:@"edit"];
    [edit setString:ns(text)];
    [edit setDelegate:box];
    [scroll setDocumentView:edit];
    [view addSubview:scroll];
    NSButton* ok = push_button(NSMakeRect(w - pad - bw, pad - 6, bw, bh), @"OK", @"ok", box, @selector(ok:));
    [ok setKeyEquivalent:@"\r"];
    NSButton* cancel = push_button(NSMakeRect(w - pad - 2 * bw - 4, pad - 6, bw, bh), @"Cancel", @"cancel", box, @selector(cancel:));
    [cancel setKeyEquivalent:@"\033"];
    [view addSubview:cancel];
    [view addSubview:ok];
    [panel center];
    [panel setInitialFirstResponder:edit];
    [panel makeFirstResponder:edit];
    [edit selectAll:nil];
    const NSInteger code = [NSApp runModalForWindow:panel];
    const std::string typed = utf8([edit string]);
    [panel setDelegate:nil];
    [edit setDelegate:nil];
    [panel orderOut:nil];
    [panel close];
    if (code == 1) text = typed;
    return code == 1;
}

bool ask(const std::string& text, bool question) {
    NSAlert* a = [[NSAlert alloc] init];
    [a setMessageText:@"RUDRA AI fill"];
    [a setInformativeText:ns(text)];
    [a setAlertStyle:question ? NSAlertStyleWarning : NSAlertStyleInformational];
    NSButton* ok = [a addButtonWithTitle:@"OK"];
    // A question deletes something: Return does not say yes to it, Escape says no.
    if (question) [ok setKeyEquivalent:@""], [[a addButtonWithTitle:@"Cancel"] setKeyEquivalent:@"\033"];
    return [a runModal] == NSAlertFirstButtonReturn;
}

}  // namespace

// ---- the progress window ----

@interface FXTDRudraProgress : NSObject <NSWindowDelegate>
- (void)showWithPoll:(std::function<rudra_adobe::Ui::Progress()>)poll cancel:(std::function<std::string()>)cancel;
- (void)hide;      // the window only: the fill goes on
- (void)forget;    // and what it asks
- (void)serve;     // the host's thread is waiting: this window's events, and only its
- (void)finish;    // for good: nothing of it runs after this
@end

@implementation FXTDRudraProgress {
    // The main thread's:
    NSPanel* _panel;
    NSTextField* _note;
    NSProgressIndicator* _bar;
    NSButton* _button;
    NSTimer* _timer;
    std::function<rudra_adobe::Ui::Progress()> _poll;
    std::function<std::string()> _cancel;
    std::string _said;   // why Cancel could not
    BOOL _ended, _asking, _serving;
    NSModalSession _session;   // while serve is being called
    unsigned _turn;      // an answer to an older window's question is dropped
    // One question at a time:
    dispatch_queue_t _queue;
}

- (instancetype)init {
    if ((self = [super init])) _queue = dispatch_queue_create("com.fxtdstudios.rudra.adobe.progress", DISPATCH_QUEUE_SERIAL);
    return self;
}

- (void)build {
    const CGFloat w = 460, h = 164, pad = 16, bw = 96, bh = 32;
    _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, w, h)
                                        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow |
                                                  NSWindowStyleMaskNonactivatingPanel
                                          backing:NSBackingStoreBuffered
                                            defer:NO];
    [_panel setReleasedWhenClosed:NO];
    [_panel setFloatingPanel:YES];
    [_panel setBecomesKeyOnlyIfNeeded:YES];
    [_panel setHidesOnDeactivate:NO];   // a fill takes long: it can be watched from another program, as on Windows
    [_panel setTitle:@"RUDRA AI fill"];
    [_panel setIdentifier:@"FXTD.RUDRA.Progress"];
    [_panel setDelegate:self];
    NSView* view = [_panel contentView];
    _note = note_label(NSMakeRect(pad, 2 * pad + bh + 20, w - 2 * pad, h - 3 * pad - bh - 20), @"");
    _bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(pad, pad + bh + 8, w - 2 * pad, 20)];
    [_bar setIndeterminate:NO];
    [_bar setMinValue:0.0];
    [_bar setMaxValue:1.0];
    _button = push_button(NSMakeRect(w - pad - bw, pad - 6, bw, bh), @"Cancel", @"cancel", self, @selector(pressed:));
    [view addSubview:_note];
    [view addSubview:_bar];
    [view addSubview:_button];
    [_panel center];
}

- (void)showWithPoll:(std::function<rudra_adobe::Ui::Progress()>)poll cancel:(std::function<std::string()>)cancel {
    if (!_panel) [self build];
    _poll = std::move(poll);
    _cancel = std::move(cancel);
    _said.clear();
    _ended = NO;
    _asking = NO;
    ++_turn;
    if (!_timer) {
        _timer = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
        [[NSRunLoop mainRunLoop] addTimer:_timer forMode:NSRunLoopCommonModes];
    }
    [_panel orderFront:nil];
    [self tick:nil];
}

- (void)tick:(NSTimer*)timer {
    if (_asking || !_poll) return;
    _asking = YES;
    [self askCancelling:NO];
}

- (void)askCancelling:(BOOL)cancelling {
    const std::function<rudra_adobe::Ui::Progress()> poll = _poll;
    const std::function<std::string()> cancel = cancelling ? _cancel : nullptr;
    const unsigned turn = _turn;
    dispatch_async(_queue, ^{
        std::string said;
        rudra_adobe::Ui::Progress p;
        try {
            if (cancel) said = cancel();
        } catch (const std::exception& e) {
            said = e.what();
        }
        try {
            if (poll) p = poll();   // reads files
        } catch (const std::exception& e) {
            p.text = e.what(), p.ended = true;
        }
        const rudra_adobe::Ui::Progress answer = p;
        const std::string why = said;
        later_on_main(^{
            [self answer:answer said:why cancelled:cancelling turn:turn];
        });
    });
}

- (void)answer:(rudra_adobe::Ui::Progress)p said:(std::string)said cancelled:(BOOL)cancelled turn:(unsigned)turn {
    if (turn != _turn || !_panel) return;
    if (cancelled) _said = said;
    else _asking = NO;
    _ended = p.ended;
    NSString* text = ns(_said.empty() ? p.text : _said + "\n" + p.text);
    if (![[_note stringValue] isEqualToString:text]) [_note setStringValue:text];
    [_bar setDoubleValue:std::clamp(p.fraction, 0.0, 1.0)];
    [_button setTitle:p.ended ? @"Close" : @"Cancel"];
}

- (void)pressed:(id)sender {
    if (_ended) [self hide];
    else [self askCancelling:YES];
}

- (BOOL)windowShouldClose:(NSWindow*)sender {
    [self hide];   // Refresh status shows it again
    return NO;
}

- (void)hide {
    [_timer invalidate];   // it holds this object
    _timer = nil;
    ++_turn;
    if (!_serving) [self endSession];
    [_panel orderOut:nil];
}

// A modal session of the progress window: the host's own windows take no events, so nothing of it is entered again while
// its effect is still in the call.
- (void)serve {
    if (_serving || ![_panel isVisible]) return;
    _serving = YES;
    if (!_session) _session = [NSApp beginModalSessionForWindow:_panel];
    [NSApp runModalSession:_session];
    // The timer and the answers, which the session leaves to the run loop.
    [[NSRunLoop currentRunLoop] runMode:NSModalPanelRunLoopMode beforeDate:[NSDate date]];
    _serving = NO;
    if (![_panel isVisible]) [self endSession];   // closed meanwhile
}

- (void)endSession {
    if (_session) [NSApp endModalSession:_session];
    _session = nullptr;
}

- (void)forget {
    [self hide];
    _poll = nullptr;
    _cancel = nullptr;
}

- (void)finish {
    [self forget];
    [_panel setDelegate:nil];
    [_panel close];
    _panel = nil;
    dispatch_sync(_queue, ^{});   // a question still being answered
}
@end

namespace rudra_adobe {

namespace {
FXTDRudraProgress* g_progress = nil;   // the main thread's
}

Ui windows_ui(void*) {
    Ui ui;
    ui.edit_prompt = [](std::string& text, const std::string& note) {
        __block bool ok = false;
        __block std::string t = text;
        on_main(^{
            ok = ::edit_prompt(t, note);
        });
        if (ok) text = t;
        return ok;
    };
    ui.message = [](const std::string& t) {
        on_main(^{
            ::ask(t, false);
        });
    };
    ui.confirm = [](const std::string& t) {
        __block bool yes = false;
        on_main(^{
            yes = ::ask(t, true);
        });
        return yes;
    };
    ui.progress = [](std::function<Ui::Progress()> poll, std::function<std::string()> cancel) {
        on_main(^{
            if (!g_progress) g_progress = [[FXTDRudraProgress alloc] init];
            [g_progress showWithPoll:poll cancel:cancel];
        });
    };
    ui.close_progress = [] {
        on_main(^{
            [g_progress forget];
        });
    };
    ui.serve = [] {
        on_main(^{
            [g_progress serve];
        });
    };
    return ui;
}

void close_windows() {
    on_main(^{
        [g_progress finish];
        g_progress = nil;
    });
}

}  // namespace rudra_adobe
