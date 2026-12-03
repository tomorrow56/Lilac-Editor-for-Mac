#include "mac_writing_tools.hpp"

#import <AppKit/AppKit.h>

@interface SakuraWritingToolsPanel : NSObject <NSWindowDelegate>
- (void)apply:(id)sender;
- (void)cancel:(id)sender;
@end

@implementation SakuraWritingToolsPanel
- (void)apply:(id)sender { [NSApp stopModalWithCode:NSModalResponseOK]; }
- (void)cancel:(id)sender { [NSApp stopModalWithCode:NSModalResponseCancel]; }
- (BOOL)windowShouldClose:(NSWindow*)window
{
    [self cancel:window];
    return NO;
}
@end

bool HasMacWritingToolsAPI()
{
    if (@available(macOS 15.2, *))
        return true;
    return false;
}

static std::optional<QString> RunWritingToolsPanel(const QString& text, bool japanese, bool test = false)
{
    if (@available(macOS 15.2, *)) {
        @autoreleasepool {
            auto* previousWindow = NSApp.keyWindow;
            auto* controller = [[SakuraWritingToolsPanel alloc] init];
            auto* panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 640, 380)
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                backing:NSBackingStoreBuffered defer:NO];
            panel.releasedWhenClosed = NO;
            panel.title = japanese ? @"文章作成ツール" : @"Writing Tools";
            panel.delegate = controller;
            [panel center];

            auto* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(16, 58, 608, 306)];
            scroll.hasVerticalScroller = YES;
            scroll.borderType = NSBezelBorder;
            auto* editor = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 590, 306)];
            editor.richText = NO;
            editor.verticallyResizable = YES;
            editor.horizontallyResizable = NO;
            editor.textContainer.widthTracksTextView = YES;
            editor.allowedWritingToolsResultOptions = NSWritingToolsResultPlainText;
            editor.font = [NSFont systemFontOfSize:14];
            editor.string = text.toNSString();
            [editor selectAll:nil];
            scroll.documentView = editor;
            [panel.contentView addSubview:scroll];

            auto* tools = [NSButton buttonWithTitle:japanese ? @"文章作成ツールを表示" : @"Show Writing Tools"
                target:editor action:@selector(showWritingTools:)];
            tools.frame = NSMakeRect(16, 17, 180, 28);
            [panel.contentView addSubview:tools];
            auto* cancel = [NSButton buttonWithTitle:japanese ? @"キャンセル" : @"Cancel"
                target:controller action:@selector(cancel:)];
            cancel.frame = NSMakeRect(402, 17, 108, 28);
            cancel.keyEquivalent = @"\e";
            [panel.contentView addSubview:cancel];
            auto* apply = [NSButton buttonWithTitle:japanese ? @"文書に反映" : @"Apply to Document"
                target:controller action:@selector(apply:)];
            apply.frame = NSMakeRect(512, 17, 112, 28);
            [panel.contentView addSubview:apply];

            [panel makeFirstResponder:editor];
            [panel makeKeyAndOrderFront:nil];
            dispatch_async(dispatch_get_main_queue(), ^{
                if (test) {
                    editor.string = [editor.string stringByAppendingString:@" updated"];
                    [controller apply:nil];
                } else if (panel.isKeyWindow) {
                    [editor showWritingTools:nil];
                }
            });
            const auto response = [NSApp runModalForWindow:panel];
            [panel orderOut:nil];
            [previousWindow makeKeyAndOrderFront:nil];
            if (response == NSModalResponseOK)
                return QString::fromNSString(editor.string);
        }
    }
    return std::nullopt;
}

std::optional<QString> EditWithMacWritingTools(const QString& text, bool japanese)
{
    return RunWritingToolsPanel(text, japanese);
}

bool HasNativeMenuItem(const QString& menuTitle, const QString& itemTitle)
{
    for (NSMenuItem* top in NSApp.mainMenu.itemArray) {
        if (![top.title isEqualToString:menuTitle.toNSString()] &&
            ![top.submenu.title isEqualToString:menuTitle.toNSString()])
            continue;
        return [top.submenu itemWithTitle:itemTitle.toNSString()] != nil;
    }
    return false;
}

bool TestMacWritingToolsPanel()
{
    return !HasMacWritingToolsAPI() ||
        RunWritingToolsPanel(QStringLiteral("文書"), true, true) == QStringLiteral("文書 updated");
}

void ShowMacCharacterViewer()
{
    [NSApp orderFrontCharacterPalette:nil];
}
