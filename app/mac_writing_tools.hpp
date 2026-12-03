#pragma once

#include <QString>
#include <optional>

bool HasMacWritingToolsAPI();
std::optional<QString> EditWithMacWritingTools(const QString& text, bool japanese);

bool HasNativeMenuItem(const QString& menuTitle, const QString& itemTitle);
bool TestMacWritingToolsPanel();

void ShowMacCharacterViewer();
