#include "mac_function_keys.hpp"
#include <QAbstractEventDispatcher>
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

Qt::Key AsciiShortcutKey(UniChar character)
{
    if (character < ' ' || character > '~')
        return Qt::Key_unknown;
    if (character >= 'a' && character <= 'z')
        character -= 'a' - 'A';
    return static_cast<Qt::Key>(character);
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
    return size == 1 ? AsciiShortcutKey(character) : Qt::Key_unknown;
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
        if (event.type != NSEventTypeKeyDown || !(flags & shortcutModifiers))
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
        // Use the layout's logical key first, and recover the Latin shortcut key during IME input.
        NSString* characters = event.charactersIgnoringModifiers;
        const auto logicalKey = characters.length == 1 ? AsciiShortcutKey([characters characterAtIndex:0])
                                                       : Qt::Key_unknown;
        if (logicalKey != Qt::Key_unknown && triggerShortcut_(QKeyCombination(modifiers, logicalKey)))
            return true;
        const auto fallbackKey = UsableAsciiKey(event.keyCode);
        return fallbackKey != Qt::Key_unknown && fallbackKey != logicalKey &&
            triggerShortcut_(QKeyCombination(modifiers, fallbackKey));
    }

private:
    std::function<bool(int)> triggerSlot_;
    std::function<bool(QKeyCombination)> triggerShortcut_;
};

NSEvent* ShortcutEvent(unsigned short code, NSEventModifierFlags modifiers, NSString* characters)
{
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:modifiers
        timestamp:0 windowNumber:0 context:nil characters:characters
        charactersIgnoringModifiers:characters isARepeat:NO keyCode:code];
}
}

std::unique_ptr<QAbstractNativeEventFilter> CreateMacFunctionKeyFilter(
    std::function<bool(int)> triggerSlot, std::function<bool(QKeyCombination)> triggerShortcut)
{
    return std::make_unique<MacFunctionKeyFilter>(std::move(triggerSlot), std::move(triggerShortcut));
}

bool TestMacFunctionKeyMapping()
{
    constexpr auto modifiers = NSEventModifierFlagControl | NSEventModifierFlagShift;
    int received = 0;
    QKeyCombination shortcut;
    auto filter = CreateMacFunctionKeyFilter([&](int slot) { received = slot; return true; },
                                            [&](QKeyCombination key) { shortcut = key; return true; });
    const auto matchesShortcut = [&](unsigned short code, NSString* kana, NSEventModifierFlags flags,
                                     Qt::KeyboardModifiers expectedModifiers) {
        return filter->nativeEventFilter("mac_generic_NSEvent", ShortcutEvent(code, flags, kana), nullptr) &&
            shortcut == QKeyCombination(expectedModifiers, UsableAsciiKey(code));
    };
    return filter->nativeEventFilter("mac_generic_NSEvent", ShortcutEvent(kVK_ANSI_1, modifiers, @"ぬ"), nullptr)
        && received == 1
        && filter->nativeEventFilter("mac_generic_NSEvent", ShortcutEvent(kVK_ANSI_A, modifiers, @"ち"), nullptr)
        && received == 11
        && !filter->nativeEventFilter("mac_generic_NSEvent", ShortcutEvent(kVK_ANSI_1, NSEventModifierFlagShift, @"ぬ"), nullptr)
        && matchesShortcut(kVK_ANSI_F, @"は", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_S, @"と", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_V, @"ひ", NSEventModifierFlagCommand, Qt::ControlModifier)
        && matchesShortcut(kVK_ANSI_Z, @"つ", NSEventModifierFlagCommand | NSEventModifierFlagShift,
                           Qt::ControlModifier | Qt::ShiftModifier);
}

bool TestDispatchMacShortcut(Qt::Key key, bool shifted, bool kana)
{
    constexpr std::array<unsigned short, 26> physicalKeys{
        kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G,
        kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M, kVK_ANSI_N,
        kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U,
        kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z
    };
    if (key < Qt::Key_A || key > Qt::Key_Z)
        return false;
    const auto code = physicalKeys.at(key - Qt::Key_A);
    const auto flags = NSEventModifierFlagCommand | (shifted ? NSEventModifierFlagShift : 0);
    const UniChar character = kana ? u'あ' : key + (shifted ? 0 : 'a' - 'A');
    auto* event = ShortcutEvent(code, flags, [NSString stringWithCharacters:&character length:1]);
    return QAbstractEventDispatcher::instance()->filterNativeEvent("mac_generic_NSEvent", event, nullptr);
}
