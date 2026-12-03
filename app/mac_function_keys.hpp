#pragma once

#include <QAbstractNativeEventFilter>
#include <functional>
#include <memory>

std::unique_ptr<QAbstractNativeEventFilter> CreateMacFunctionKeyFilter(std::function<bool(int)> trigger);
bool TestMacFunctionKeyMapping();
