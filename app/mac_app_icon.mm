#import <AppKit/AppKit.h>
#include <QString>

void ShowMacAboutPanel(const QString& version)
{
    auto* application = NSApplication.sharedApplication;
    [application orderFrontStandardAboutPanelWithOptions:@{
        NSAboutPanelOptionApplicationName: @"Lilac Editor",
        NSAboutPanelOptionApplicationIcon: application.applicationIconImage,
        NSAboutPanelOptionApplicationVersion: version.toNSString(),
        NSAboutPanelOptionVersion: @""
    }];
}

bool MacAboutMenuIsFirst(const QString& title)
{
    NSMenu* menu = NSApp.mainMenu.itemArray.firstObject.submenu;
    NSMutableArray<NSMenuItem*>* visible = [NSMutableArray array];
    for (NSMenuItem* item in menu.itemArray) {
        if (!item.hidden)
            [visible addObject:item];
    }
    return visible.count >= 3 && [visible[0].title isEqualToString:title.toNSString()] &&
        visible[1].separatorItem && [visible[2].keyEquivalent isEqualToString:@","];
}

bool SetMacApplicationIcon()
{
    NSBundle* bundle = NSBundle.mainBundle;
    NSString* iconFile = [bundle objectForInfoDictionaryKey:@"CFBundleIconFile"];
    if (iconFile.length == 0)
        return false;

    NSURL* iconURL = [bundle URLForResource:iconFile withExtension:nil];
    if (!iconURL)
        return false;

    NSImage* icon = [[NSImage alloc] initWithContentsOfURL:iconURL];
    const bool valid = icon && icon.isValid;
    if (valid)
        NSApplication.sharedApplication.applicationIconImage = icon;
    [icon release];
    return valid;
}
