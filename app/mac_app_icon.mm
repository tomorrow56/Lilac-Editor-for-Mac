#import <AppKit/AppKit.h>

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
