#include "document.hpp"

#include <cstdlib>
#include <iostream>
#include <stdexcept>

#define CHECK(condition) do { \
    if (!(condition)) { \
        std::cerr << "Line " << __LINE__ << ": " << #condition << '\n'; \
        std::exit(1); \
    } \
} while (false)

int main()
{
    sakura::Document document(u"桜\r\n \t\n\U0001F338\r");
    CHECK(document.LineAt(0)->text == u"桜");
    CHECK(document.LineAt(0)->ending == u"\r\n");
    CHECK(document.LineAt(1)->IsEmptyLine());
    CHECK(document.LineAt(2)->text.size() == 2);
    CHECK(document.LineAt(2)->ending == u"\r");
    CHECK(document.LineAt(3)->text.empty());
    CHECK(!document.LineAt(4));
    CHECK(!document.Modified());
    CHECK(!document.Undo());

    CHECK(document.Replace(0, 1, u"春"));
    document.MarkSaved();
    CHECK(document.Replace(1, 2, u""));
    CHECK(document.Modified());
    CHECK(document.Undo());
    CHECK(!document.Modified());
    CHECK(document.Undo());
    CHECK(document.Modified());
    CHECK(document.Redo());
    CHECK(!document.Modified());
    CHECK(document.Undo());
    CHECK(document.Replace(0, 1, u"秋"));
    CHECK(document.Modified());
    CHECK(!document.CanRedo());
    CHECK(!document.Replace(0, 1, u"秋"));
    CHECK(document.Text() == u"秋\r\n \t\n\U0001F338\r");

    try {
        document.Replace(7, 1, u"");
        CHECK(false);
    } catch (const std::invalid_argument&) {}
    try {
        document.Replace(0, 0, std::u16string(1, char16_t{0xd800}));
        CHECK(false);
    } catch (const std::invalid_argument&) {}
    try {
        document.Replace(100, 0, u"");
        CHECK(false);
    } catch (const std::out_of_range&) {}
    CHECK(document.Text() == u"秋\r\n \t\n\U0001F338\r");
    CHECK(document.Undo());
    CHECK(document.Text() == u"桜\r\n \t\n\U0001F338\r");
}
