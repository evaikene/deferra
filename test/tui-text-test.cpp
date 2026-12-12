#include "support/operational_log_capture.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::TextMetrics;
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

TEST_CASE("TUI metrics measure only the first line in terminal columns", "[tui][text]")
{
    CHECK(TextMetrics::width({}) == 0);
    CHECK(TextMetrics::width("\nsecond") == 0);
    CHECK(TextMetrics::width("\rsecond") == 0);
    CHECK(TextMetrics::width("first\nsecond") == 5);
    CHECK(TextMetrics::width("first\rsecond") == 5);
    CHECK(TextMetrics::width("first\r\nsecond") == 5);

    CHECK(TextMetrics::width("ä…") == 2);
    CHECK(TextMetrics::width("界") == 2);
    CHECK(TextMetrics::width("e\u0301\u036f") == 1);
    CHECK(TextMetrics::width("界\u0301") == 2);
}

TEST_CASE("TUI metrics skip controls and count replacements without logging", "[tui][text]")
{
    jb::test::OperationalLogGuard logs;
    CHECK(TextMetrics::width("\x1b[2J\x1b[0m") == 0);
    CHECK(TextMetrics::width("a\x1b]title\nhidden\ab") == 2);
    CHECK(TextMetrics::width("a\0\b\x7f\u0085\u202eb"sv) == 2);
    CHECK(TextMetrics::width("a\xffZ\xe2\x82") == 5);
    CHECK(TextMetrics::width("\u0301") == 1);
    CHECK(TextMetrics::width("e\x1b[0m\u0301") == 2);
    CHECK(logs.capture->records().empty());
}

TEST_CASE("TUI metrics return the advance from the supplied tab origin", "[tui][text]")
{
    CHECK(TextMetrics::width("a\tb") == 9);
    CHECK(TextMetrics::width("\tb", 5) == 4);
    CHECK(TextMetrics::width("\t\t", 8) == 16);
    CHECK(TextMetrics::width("界\t", 9) == 7);

    // Tab stops remain exact after the scanner's absolute column saturates.
    constexpr auto maximum = std::numeric_limits<int>::max();
    CHECK(TextMetrics::width("", maximum) == 0);
    CHECK(TextMetrics::width("界", maximum - 1) == 2);
    CHECK(TextMetrics::width("a\t", maximum) == 9);
}

TEST_CASE("TUI metrics fall back to column zero after one fatal log for a negative origin", "[tui][text]")
{
    jb::test::OperationalLogGuard logs;
    CHECK(TextMetrics::width("\tb", -1) == 9);

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}

TEST_CASE("TUI scalar widths preserve printable and combining widths", "[tui][text]")
{
    jb::test::OperationalLogGuard logs;
    CHECK(TextMetrics::codepoint_width(U'A') == 1);
    CHECK(TextMetrics::codepoint_width(U'…') == 1);
    CHECK(TextMetrics::codepoint_width(U'界') == 2);
    CHECK(TextMetrics::codepoint_width(U'\u0301') == 0);
    CHECK(logs.capture->records().empty());
}

TEST_CASE("TUI scalar widths fall back to one column after fatal logging", "[tui][text]")
{
    for (auto codepoint : {char32_t{0xd800}, char32_t{0x110000}, U'\t', U'\x1b', U'\u202e', U'\ufe0f'}) {
        CAPTURE(static_cast<unsigned int>(codepoint));
        jb::test::OperationalLogGuard logs;
        CHECK(TextMetrics::codepoint_width(codepoint) == 1);

        auto const records = logs.capture->records();
        REQUIRE(records.size() == 1);
        CHECK(records.front().level == jb::core::LogLevel::Fatal);
    }
}
