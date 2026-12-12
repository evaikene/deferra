#include <jb/tui/text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::TextSanitizer;

TEST_CASE("TUI sanitizer preserves printable clusters and returns owned text", "[tui][text]")
{
    CHECK(TextSanitizer::sanitize_for_display({}).empty());

    auto const text = [] {
        std::string const source = "JobU: ä界 e\u0301\u036f …";
        return TextSanitizer::sanitize_for_display(source);
    }();
    CHECK(text == "JobU: ä界 e\u0301\u036f …");
}

TEST_CASE("TUI sanitizer normalizes line endings and preserves literal tabs", "[tui][text]")
{
    CHECK(TextSanitizer::sanitize_for_display("a\r\nb\rc\nd\te") == "a\nb\nc\nd\te");
    CHECK(TextSanitizer::sanitize_for_display("\t\t\r\n\n\r") == "\t\t\n\n\n");
}

TEST_CASE("TUI sanitizer removes terminal sequences and forbidden controls", "[tui][text]")
{
    CHECK(TextSanitizer::sanitize_for_display("\x1b[31mred\x1b[0m") == "red");
    CHECK(TextSanitizer::sanitize_for_display("a\x1b]0;title\ab\x1bPdata\x1b\\c") == "abc");
    CHECK(TextSanitizer::sanitize_for_display("a\x9bKb\xc2\x9dtitle\a!") == "ab!");
    CHECK(TextSanitizer::sanitize_for_display("a\0b\b\x7f\u0085\u202ec"sv) == "abc");
    CHECK(TextSanitizer::sanitize_for_display("visible\x1b]hidden\nstill hidden") == "visible");
    CHECK(TextSanitizer::sanitize_for_display("visible\x1bPhidden\aend") == "visible");
}

TEST_CASE("TUI sanitizer replaces malformed bytes and unattached marks", "[tui][text]")
{
    CHECK(TextSanitizer::sanitize_for_display("a\xffZ\xe2\x82") == "a�Z��");
    CHECK(TextSanitizer::sanitize_for_display("\u0301e\u0301") == "�e\u0301");
    CHECK(TextSanitizer::sanitize_for_display("e\x1b[0m\u0301") == "e�");
}
