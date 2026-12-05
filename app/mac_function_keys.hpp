#pragma once

#include <QAbstractNativeEventFilter>
#include <QtCore/qnamespace.h>
#include <functional>
#include <memory>

std::unique_ptr<QAbstractNativeEventFilter> CreateMacFunctionKeyFilter(
    std::function<bool(int)> triggerSlot, std::function<bool(QKeyCombination)> triggerShortcut);
bool TestMacFunctionKeyMapping();
bool TestDispatchMacShortcut(Qt::Key key, bool shifted, bool kana);
