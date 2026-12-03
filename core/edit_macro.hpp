#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sakura {

struct MacroEdit {
    std::ptrdiff_t offset;
    std::size_t removed;
    std::u16string inserted;
};

struct EditMacro {
    std::vector<MacroEdit> edits;
    std::ptrdiff_t finalCaret = 0;
};

struct MacroPatch {
    std::size_t offset;
    std::size_t removed;
    std::u16string inserted;
    std::size_t caret;
};

// Validate every edit before returning a single replacement for one-step Undo.
std::optional<MacroPatch> PlanMacro(std::u16string_view text, std::size_t anchor, const EditMacro& macro);

} // namespace sakura
