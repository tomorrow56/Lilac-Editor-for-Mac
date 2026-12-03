#include "edit_macro.hpp"
#include "document.hpp"

#include <limits>
#include <stdexcept>

namespace sakura {
namespace {
std::optional<std::size_t> Position(std::size_t anchor, std::ptrdiff_t offset, std::size_t limit)
{
    if (anchor > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()))
        return {};
    const auto signedAnchor = static_cast<std::ptrdiff_t>(anchor);
    if (offset < -signedAnchor || offset > std::numeric_limits<std::ptrdiff_t>::max() - signedAnchor)
        return {};
    const auto position = static_cast<std::size_t>(signedAnchor + offset);
    return position <= limit ? std::optional(position) : std::nullopt;
}

bool SplitsPair(std::u16string_view text, std::size_t position)
{
    return position < text.size() && text[position] >= 0xdc00 && text[position] <= 0xdfff;
}
}

std::optional<MacroPatch> PlanMacro(std::u16string_view text, std::size_t anchor, const EditMacro& macro)
{
    if (anchor > text.size() || SplitsPair(text, anchor))
        return {};
    Document working{std::u16string(text)};
    for (const auto& edit : macro.edits) {
        const auto position = Position(anchor, edit.offset, working.Text().size());
        if (!position || edit.removed > working.Text().size() - *position)
            return {};
        try {
            working.Replace(*position, edit.removed, edit.inserted);
        } catch (const std::invalid_argument&) {
            return {};
        }
    }

    const auto updated = working.Text();
    const auto caret = Position(anchor, macro.finalCaret, updated.size());
    if (!caret || SplitsPair(updated, *caret))
        return {};

    std::size_t start = 0;
    while (start < text.size() && start < updated.size() && text[start] == updated[start])
        ++start;
    if (SplitsPair(text, start) || SplitsPair(updated, start))
        --start;
    std::size_t oldEnd = text.size();
    std::size_t newEnd = updated.size();
    while (oldEnd > start && newEnd > start && text[oldEnd - 1] == updated[newEnd - 1]) {
        --oldEnd;
        --newEnd;
    }
    if (SplitsPair(text, oldEnd) || SplitsPair(updated, newEnd)) {
        ++oldEnd;
        ++newEnd;
    }
    return MacroPatch{start, oldEnd - start, std::u16string(updated.substr(start, newEnd - start)), *caret};
}

} // namespace sakura
