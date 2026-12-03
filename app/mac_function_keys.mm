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

class MacFunctionKeyFilter : public QAbstractNativeEventFilter {
public:
    explicit MacFunctionKeyFilter(std::function<bool(int)> trigger) : trigger_(std::move(trigger)) {}

    bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override
    {
        if (type != "mac_generic_NSEvent")
            return false;
        const int slot = FunctionSlot(static_cast<NSEvent*>(message));
        return slot != 0 && trigger_(slot);
    }

private:
    std::function<bool(int)> trigger_;
};
}

std::unique_ptr<QAbstractNativeEventFilter> CreateMacFunctionKeyFilter(std::function<bool(int)> trigger)
{
    return std::make_unique<MacFunctionKeyFilter>(std::move(trigger));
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
    auto filter = CreateMacFunctionKeyFilter([&](int slot) { received = slot; return true; });
    return filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_1, modifiers, @"ぬ"), nullptr)
        && received == 1
        && filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_A, modifiers, @"ち"), nullptr)
        && received == 11
        && !filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_1, NSEventModifierFlagShift, @"ぬ"), nullptr)
        && !filter->nativeEventFilter("mac_generic_NSEvent", simulate(kVK_ANSI_V, NSEventModifierFlagCommand, @"v"), nullptr);
}
