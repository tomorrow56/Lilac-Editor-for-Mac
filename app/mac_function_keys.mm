#include "mac_function_keys.hpp"
#include <QByteArray>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

#include <algorithm>
#include <array>
#include <utility>

namespace {
int FunctionSlot(NSEvent* event)
{
    constexpr auto modifiers = NSEventModifierFlagControl | NSEventModifierFlagShift |
        NSEventModifierFlagOption | NSEventModifierFlagCommand;
    constexpr auto expected = NSEventModifierFlagControl | NSEventModifierFlagShift;
    if (event.type != NSEventTypeKeyDown || (event.modifierFlags & modifiers) != expected)
        return 0;

    constexpr std::array<unsigned short, 20> codes{
        kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4, kVK_ANSI_5,
        kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9, kVK_ANSI_0,
        kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E,
        kVK_ANSI_F, kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J
    };
    const auto found = std::find(codes.begin(), codes.end(), event.keyCode);
    return found == codes.end() ? 0 : static_cast<int>(found - codes.begin()) + 1;
}

bool ContainsKana(NSString* text)
{
    for (NSUInteger i = 0; i < text.length; ++i) {
        const auto symbol = [text characterAtIndex:i];
        if ((symbol >= 0x3040 && symbol <= 0x30ff) || (symbol >= 0xff66 && symbol <= 0xff9f))
            return true;
    }
    return false;
}

bool JapaneseInputSource()
{
    const auto source = TISCopyCurrentKeyboardInputSource();
    if (!source)
        return false;
    const auto languages = static_cast<CFArrayRef>(TISGetInputSourceProperty(source, kTISPropertyInputSourceLanguages));
    const bool japanese = languages && CFArrayContainsValue(languages, CFRangeMake(0, CFArrayGetCount(languages)),
                                                           CFSTR("ja"));
    CFRelease(source);
    return japanese;
}

Qt::Key UsableAsciiKey(unsigned short code)
{
    const auto source = TISCopyCurrentASCIICapableKeyboardLayoutInputSource();
    if (!source)
        return Qt::Key_unknown;
    const auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData));
    UniChar character = 0;
    UniCharCount size = 0;
    UInt32 deadKeyState = 0;
    if (data) {
        const auto* layout = reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(data));
        UCKeyTranslate(layout, code, kUCKeyActionDown, 0, LMGetKbdType(), kUCKeyTranslateNoDeadKeysMask,
                       &deadKeyState, 1, &size, &character);
    }
    CFRelease(source);
    if (size != 1 || character < ' ' || character > '~')
        return Qt::Key_unknown;
    if (character >= 'a' && character <= 'z')
        character -= 'a' - 'A';
    return static_cast<Qt::Key>(character);
}

class MacFunctionKeyFilter : public QAbstractNativeEventFilter {
public:
    MacFunctionKeyFilter(std::function<bool(int)> triggerSlot,
                         std::function<bool(QKeyCombination)> triggerShortcut)
        : triggerSlot_(std::move(triggerSlot)), triggerShortcut_(std::move(triggerShortcut)) {}

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override
    {
        if (type != "mac_generic_NSEvent")
            return false;
        auto* event = static_cast<NSEvent*>(message);
        if (const int slot = FunctionSlot(event); slot && triggerSlot_(slot))
            return true;
        constexpr auto shortcutModifiers = NSEventModifierFlagCommand | NSEventModifierFlagControl;
        const auto flags = event.modifierFlags;
        if (event.type != NSEventTypeKeyDown || !(flags & shortcutModifiers) ||
            (!ContainsKana(event.characters) && !ContainsKana(event.charactersIgnoringModifiers) &&
             !JapaneseInputSource()))
            return false;

        const auto key = UsableAsciiKey(event.keyCode);
        if (key == Qt::Key_unknown)
            return false;
        Qt::KeyboardModifiers modifiers;
        if (flags & NSEventModifierFlagCommand)
            modifiers |= Qt::ControlModifier;
        if (flags & NSEventModifierFlagControl)
            modifiers |= Qt::MetaModifier;
        if (flags & NSEventModifierFlagShift)
            modifiers |= Qt::ShiftModifier;
        if (flags & NSEventModifierFlagOption)
            modifiers |= Qt::AltModifier;
        return triggerShortcut_(QKeyCombination(modifiers, key));
    }

private:
    std::function<bool(int)> triggerSlot_;
    std::function<bool(QKeyCombination)> triggerShortcut_;
};
}

std::unique_ptr<QAbstractNativeEventFilter> CreateMacFunctionKeyFilter(
    std::function<bool(int)> triggerSlot, std::function<bool(QKeyCombination)> triggerShortcut)
{
    return std::make_unique<MacFunctionKeyFilter>(std::move(triggerSlot), std::move(triggerShortcut));
}

bool TestMacFunctionKeyMapping()
{
    const auto simulate = [](unsigned short code, NSEventModifierFlags modifiers, NSString* characters) {
        return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:modifiers
            timestamp:0 windowNumber:0 context:nil characters:characters
            charactersIgnoringModifiers:characters isARepeat:NO keyCode:code];
    };
    constexpr auto modifiers = NSEventModifierFlagControl | NSEventModifierFlagShift;
    int received = 0;
    QKeyCombination shortcut;
    auto filter = CreateMacFunctionKeyFilter([&](int slot) { received = slot; return true; },
                                            [&](QKeyCombination key) { shortcut = key; return true; });
    const auto matchesShortcut = [&](unsigned short code, NSString* kana, NSEventModifierFlags flags,
                                     Qt::KeyboardModifiers expectedModifiers) {
        return filter->nativeEventFilter("mac_generic_NSEvent", simulate(code, flags, kana), nullptr) &&
            shortcut == QKeyCombination(expectedModifiers, UsableAsciiKey(code));
    };
    return filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_1, modifiers, @"ぬ"), nullptr)
        && received == 1
        && filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_A, modifiers, @"ち"), nullptr)
        && received == 11
        && !filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_1, NSEventModifierFlagShift, @"ぬ"), nullptr)
        && matchesShortcut(kVK_ANSI_F, @"は", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_S, @"と", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_V, @"ひ", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_Z, @"つ", NSEventModifierFlagCommand | NSEventModifierFlagShift,
                           Qt::ControlModifier | Qt::ShiftModifier);
}
