// Adapted from Sakura Editor's CDocLine and COpeBuf.
// Copyright (C) 1998-2001 Norio Nakatani
// Copyright (C) 2001 hor, genta
// Copyright (C) 2002 MIK, YAZAKI
// Copyright (C) 2018-2026 Sakura Editor Organization
// SPDX-License-Identifier: Zlib
#include "document.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sakura {
namespace {
bool IsHighSurrogate(char16_t value)
{
    return value >= 0xd800 && value <= 0xdbff;
}

bool IsLowSurrogate(char16_t value)
{
    return value >= 0xdc00 && value <= 0xdfff;
}

void CheckUtf16(std::u16string_view text)
{
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (IsHighSurrogate(text[i])) {
            if (++i == text.size() || !IsLowSurrogate(text[i]))
                throw std::invalid_argument("Unpaired UTF-16 high surrogate");
        } else if (IsLowSurrogate(text[i])) {
            throw std::invalid_argument("Unpaired UTF-16 low surrogate");
        }
    }
}
} // namespace

bool Line::IsEmptyLine() const noexcept
{
    return std::all_of(text.begin(), text.end(), [](char16_t c) {
        return c == u' ' || c == u'\t';
    });
}

Document::Document(std::u16string text) : text_(std::move(text))
{
    CheckUtf16(text_);
}

std::optional<Line> Document::LineAt(std::size_t index) const noexcept
{
    const std::u16string_view text = text_;
    std::size_t start = 0;
    for (;;) {
        const auto delimiter = text.find_first_of(u"\r\n", start);
        if (delimiter == text.npos) {
            if (index == 0)
                return Line{text.substr(start), {}};
            return std::nullopt;
        }
        const std::size_t length = text.substr(delimiter, 2) == u"\r\n" ? 2 : 1;
        if (index == 0)
            return Line{text.substr(start, delimiter - start), text.substr(delimiter, length)};
        --index;
        start = delimiter + length;
    }
}

bool Document::Replace(std::size_t offset, std::size_t length, std::u16string_view replacement)
{
    if (offset > text_.size() || length > text_.size() - offset)
        throw std::out_of_range("Invalid document range");
    const auto splitsPair = [this](std::size_t i) {
        return i < text_.size() && IsLowSurrogate(text_[i]);
    };
    if (splitsPair(offset) || splitsPair(offset + length))
        throw std::invalid_argument("Edit splits a UTF-16 surrogate pair");
    CheckUtf16(replacement);

    const auto removed = Text().substr(offset, length);
    if (removed == replacement)
        return false;
    Edit edit{offset, std::u16string(removed), std::u16string(replacement)};
    if (cursor_ == history_.size() && cursor_ == history_.capacity()) {
        const auto size = history_.size();
        history_.reserve(size + std::max<std::size_t>(1, size / 2));
    }
    text_.replace(offset, length, edit.inserted);
    if (saved_ && *saved_ > cursor_)
        saved_.reset();
    history_.resize(cursor_);
    history_.push_back(std::move(edit));
    ++cursor_;
    return true;
}

bool Document::Undo()
{
    if (!CanUndo())
        return false;
    const auto& edit = history_[cursor_ - 1];
    text_.replace(edit.offset, edit.inserted.size(), edit.removed);
    --cursor_;
    return true;
}

bool Document::Redo()
{
    if (!CanRedo())
        return false;
    const auto& edit = history_[cursor_];
    text_.replace(edit.offset, edit.removed.size(), edit.inserted);
    ++cursor_;
    return true;
}

} // namespace sakura
