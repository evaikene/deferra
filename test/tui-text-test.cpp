#include "support/operational_log_capture.hpp"
#include "text_priv.hpp"

#include <jb/core/logging.hpp>
#include <jb/tui/text.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::AlignBottom;
using jb::tui::AlignHCenter;
using jb::tui::AlignLeft;
using jb::tui::Alignment;
using jb::tui::AlignRight;
using jb::tui::AlignTop;
using jb::tui::AlignVCenter;
using jb::tui::TextElideMode;
using jb::tui::detail::normalize_alignment;
using enum jb::tui::TextElideMode;
using jb::tui::TextMetrics;
using jb::tui::TextSanitizer;

TEST_CASE("Alignment preserves each selected axis and defaults missing choices", "[tui][text]")
{
    jb::test::OperationalLogGuard logs;
    CHECK(normalize_alignment({}).bits() == (AlignLeft | AlignTop).bits());
    for (auto horizontal : {AlignLeft, AlignRight, AlignHCenter}) {
        CHECK(normalize_alignment(horizontal).bits() == (horizontal | AlignTop).bits());
        for (auto vertical : {AlignTop, AlignBottom, AlignVCenter}) {
            auto const both = horizontal | vertical;
            CHECK(normalize_alignment(both).bits() == both.bits());
        }
    }
    CHECK(normalize_alignment(AlignBottom).bits() == (AlignLeft | AlignBottom).bits());
    CHECK(logs.capture->records().empty());
}

TEST_CASE("Alignment reports unknown bits and defaults only conflicting axes", "[tui][text]")
{
    auto const check_invalid = [](Alignment input, Alignment expected, std::size_t errors) {
        jb::test::OperationalLogGuard logs;
        CHECK(normalize_alignment(input).bits() == expected.bits());
        auto const records = logs.capture->records();
        REQUIRE(records.size() == errors);
        for (auto const& record : records) {
            CHECK(record.level == jb::core::LogLevel::Fatal);
        }
    };

    constexpr Alignment unknown{0x8000U};
    check_invalid(unknown, AlignLeft | AlignTop, 1);
    check_invalid(unknown | AlignRight | AlignBottom, AlignRight | AlignBottom, 1);
    check_invalid(AlignRight | AlignHCenter | AlignBottom, AlignLeft | AlignBottom, 1);
    check_invalid(AlignRight | AlignTop | AlignBottom | AlignVCenter, AlignRight | AlignTop, 1);
    check_invalid(unknown | AlignLeft | AlignRight | AlignBottom | AlignVCenter, AlignLeft | AlignTop, 3);
}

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

TEST_CASE("TUI elision returns the sanitized first line without a marker when it fits", "[tui][text]")
{
    for (auto mode : {ElideNone, ElideLeft, ElideMiddle, ElideRight}) {
        CAPTURE(mode);
        CHECK(TextMetrics::elided_text("", 1, mode).empty());
        CHECK(TextMetrics::elided_text("\x1b[2J\nignored", 1, mode).empty());
        CHECK(TextMetrics::elided_text("\t\x1b[31mA\xff\r\nignored", 5, 5, mode, "wide marker") == "   A�");
        CHECK(TextMetrics::elided_text("a\x1b]title\nhidden\ab\0\b\u202ec\rignored"sv, 4, mode) == "abc");
    }
}

TEST_CASE("TUI elision reserves marker columns only for overflowing lines that request one", "[tui][text]")
{
    CHECK(TextMetrics::elided_text("abcdefgh", 6) == "abcde…");
    CHECK(TextMetrics::elided_text("abcdefgh", 6, ElideNone, "!!") == "abcdef");
    CHECK(TextMetrics::elided_text("abcdefgh", 6, ElideLeft) == "…defgh");
    CHECK(TextMetrics::elided_text("abcdefgh", 6, ElideMiddle) == "ab…fgh");
    CHECK(TextMetrics::elided_text("abcdefgh", 6, ElideMiddle, "..") == "ab..gh");
    CHECK(TextMetrics::elided_text("abc", 2, ElideMiddle) == "…c");
    CHECK(TextMetrics::elided_text("ab", 1) == "…");
    CHECK(TextMetrics::elided_text("a\x1b[0m\xffyz\nignored", 3) == "a�…");
}

TEST_CASE("TUI elision keeps wide glyphs and combining clusters intact", "[tui][text]")
{
    CHECK(TextMetrics::elided_text("界a", 1, ElideNone).empty());
    CHECK(TextMetrics::elided_text("e\u0301界x", 3) == "e\u0301…");
    CHECK(TextMetrics::elided_text("abc界\u0301", 3, ElideLeft) == "…界\u0301");
    CHECK(TextMetrics::elided_text("abc界", 2, ElideLeft) == "…");

    // Neither side can spend the other side's unused column.
    CHECK(TextMetrics::elided_text("界abcd", 4, ElideMiddle) == "…cd");
    CHECK(TextMetrics::elided_text("abcd界", 3, ElideMiddle) == "a…");
    CHECK(TextMetrics::elided_text("a界bc", 4, ElideMiddle) == "a…bc");
}

TEST_CASE("TUI elision keeps tab expansions whole at their original columns", "[tui][text]")
{
    CHECK(TextMetrics::elided_text("a\tb", 7, ElideNone) == "a");
    CHECK(TextMetrics::elided_text("a\tb", 8, ElideNone) == "a       ");
    CHECK(TextMetrics::elided_text("\tabc", 5, 4) == "   …");
    CHECK(TextMetrics::elided_text("\tabc", 5, 3) == "…");

    // The tab after six letters spans two columns even after removing those letters.
    CHECK(TextMetrics::elided_text("abcdef\tz", 4, ElideLeft) == "…  z");
    CHECK(TextMetrics::elided_text("abcdef\tz", 3, ElideLeft) == "…z");
    CHECK(TextMetrics::elided_text("abcdef\tz", 6, ElideMiddle) == "ab…  z");

    // The marker starts at column five independently of the retained prefix.
    CHECK(TextMetrics::elided_text("abcdefg", 5, 6, ElideRight, "\t!") == "ab   !");
    CHECK(TextMetrics::elided_text("abcdefg", 5, 2, ElideLeft, "\t!").empty());
}

TEST_CASE("TUI elision sanitizes and shortens untrusted markers at whole units", "[tui][text]")
{
    for (auto mode : {ElideLeft, ElideMiddle, ElideRight}) {
        CAPTURE(mode);
        CHECK(TextMetrics::elided_text("abcd", 1, mode, "") == "…");
        CHECK(TextMetrics::elided_text("abcd", 1, mode, "\x1b]hidden\a\u202e\n!") == "…");
        CHECK(TextMetrics::elided_text("abcd", 2, mode, "\x1b[31m!\xff\b\rignored") == "!�");
        CHECK(TextMetrics::elided_text("abcd", 2, mode, "e\u0301界") == "e\u0301");
        CHECK(TextMetrics::elided_text("abcd", 1, mode, "界.").empty());
        CHECK(TextMetrics::elided_text("abcd", 2, mode, "!\t") == "!");
    }
}

TEST_CASE("TUI elision handles extreme columns and validates options only for positive budgets", "[tui][text]")
{
    constexpr auto maximum = std::numeric_limits<int>::max();
    constexpr auto invalid = static_cast<TextElideMode>(255);
    CHECK(TextMetrics::elided_text("a\tz", maximum, maximum) == "a        z");
    CHECK(TextMetrics::elided_text("a\tz", maximum, 9) == "a…");
    CHECK(TextMetrics::elided_text("abcd", maximum, 3, ElideRight, "\t") == "ab ");

    jb::test::OperationalLogGuard logs;
    CHECK(TextMetrics::elided_text("abc", -1, 0, invalid).empty());
    CHECK(TextMetrics::elided_text("abc", -1, std::numeric_limits<int>::min(), invalid).empty());
    CHECK(logs.capture->records().empty());

    SECTION("negative origin falls back once for both content and marker")
    {
        CHECK(TextMetrics::elided_text("\tabc", -1, 9, ElideRight, "\t") == "        ");
    }
    SECTION("unknown mode falls back to right elision")
    {
        CHECK(TextMetrics::elided_text("abcdef", 3, invalid) == "ab…");
    }
    SECTION("unknown mode is diagnosed even when the line fits")
    {
        CHECK(TextMetrics::elided_text("abc", 3, invalid) == "abc");
    }

    auto const records = logs.capture->records();
    REQUIRE(records.size() == 1);
    CHECK(records.front().level == jb::core::LogLevel::Fatal);
}

TEST_CASE("TUI elision always returns safe single-line text within the column budget", "[tui][text]")
{
    jb::test::OperationalLogGuard logs;
    constexpr auto                text = "a\x1b[2J界\tb\0\u0085e\u0301\xff\t\x1b]hidden\a\u202eZ\nignored"sv;
    for (auto mode : {ElideNone, ElideLeft, ElideMiddle, ElideRight}) {
        for (auto origin : {0, 5, 8, std::numeric_limits<int>::max()}) {
            for (auto marker : {"…"sv, "\t!"sv, "\x9bK界\xff"sv, "\x1bPunterminated"sv}) {
                for (int budget = -1; budget <= 18; ++budget) {
                    CAPTURE(mode, origin, marker, budget);
                    auto const result = TextMetrics::elided_text(text, origin, budget, mode, marker);
                    CHECK(TextMetrics::width(result, origin) <= std::max(budget, 0));
                    CHECK(TextSanitizer::sanitize_for_display(result) == result);
                    CHECK(result.find_first_of("\t\r\n") == std::string::npos);
                }
            }
        }
    }
    CHECK(logs.capture->records().empty());
}
