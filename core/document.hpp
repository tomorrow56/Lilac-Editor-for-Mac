// Adapted from Sakura Editor. See LICENSE and README.md.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sakura {

struct Line {
    std::u16string_view text;
    std::u16string_view ending;

    bool IsEmptyLine() const noexcept;
};

class Document {
public:
    explicit Document(std::u16string text = {});

    // Offsets are UTF-16 code units. Returned views expire after a mutation.
    std::u16string_view Text() const noexcept { return text_; }
    std::optional<Line> LineAt(std::size_t index) const noexcept;
    bool Replace(std::size_t offset, std::size_t length, std::u16string_view text);
    bool CanUndo() const noexcept { return cursor_ > 0; }
    bool CanRedo() const noexcept { return cursor_ < history_.size(); }
    bool Undo();
    bool Redo();
    void MarkSaved() noexcept { saved_ = cursor_; }
    bool Modified() const noexcept { return saved_ != cursor_; }

private:
    struct Edit {
        std::size_t offset;
        std::u16string removed;
        std::u16string inserted;
    };

    std::u16string text_;
    std::vector<Edit> history_;
    std::size_t cursor_ = 0;
    std::optional<std::size_t> saved_ = 0;
};

} // namespace sakura
