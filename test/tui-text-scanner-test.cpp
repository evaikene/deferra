#include "text_scanner_priv.hpp"

#include "support/operational_log_capture.hpp"
#include "unicode_priv.hpp"

#include <jb/core/logging.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::detail::DisplayCluster;
using jb::tui::detail::DisplayClusterKind;
using jb::tui::detail::TextScanMode;
using jb::tui::detail::TextScanner;
using jb::tui::detail::validate_display_cluster;

namespace {

constexpr auto modes = std::array{TextScanMode::SingleLine, TextScanMode::DisplaySanitization};

void check_next(TextScanner& scanner, DisplayCluster expected)
{
    auto const record = scanner.next();
    REQUIRE(record);
    CHECK(record->kind == expected.kind);
    CHECK(record->text == expected.text);
    CHECK(record->column == expected.column);
    CHECK(record->width == expected.width);
    CHECK(record->single_codepoint == expected.single_codepoint);
    CHECK(record->codepoint == expected.codepoint);
    CHECK(record->source_begin == expected.source_begin);
    CHECK(record->source_end == expected.source_end);
    CHECK(record->generated == expected.generated);

    if (record->kind == DisplayClusterKind::Text || record->kind == DisplayClusterKind::Replacement) {
        CHECK(validate_display_cluster(record->text) == record->width);
    }
}

void check_envelope(std::string_view sequence, bool terminated)
{
    // Mark both sides so under-consumption and loss of the first following scalar are visible.
    auto const input = "a" + std::string{sequence} + "界";
    for (auto mode : modes) {
        TextScanner scanner{input, {.mode = mode}};
        check_next(scanner, {.text = "a", .width = 1, .single_codepoint = true, .codepoint = U'a', .source_end = 1});
        if (terminated) {
            check_next(scanner,
                       {.text             = "界",
                        .column           = 1,
                        .width            = 2,
                        .single_codepoint = true,
                        .codepoint        = U'界',
                        .source_begin     = sequence.size() + 1,
                        .source_end       = input.size()});
        }
        CHECK_FALSE(scanner.next());
    }
}

void check_scan_invariants(std::string_view input)
{
    for (auto mode : modes) {
        TextScanner scanner{input, {.mode = mode}};
        std::size_t previous_end = 0;
        while (auto record = scanner.next()) {
            REQUIRE(record->source_begin >= previous_end);
            REQUIRE(record->source_end > record->source_begin);
            REQUIRE(record->source_end <= input.size());
            previous_end = record->source_end;

            if (record->kind == DisplayClusterKind::Text || record->kind == DisplayClusterKind::Replacement) {
                REQUIRE(validate_display_cluster(record->text) == record->width);
            }
            if (!record->generated) {
                REQUIRE(record->text == input.substr(record->source_begin, record->source_end - record->source_begin));
            }
        }
        REQUIRE_FALSE(scanner.next());
    }
}

} // namespace

TEST_CASE("TUI scanner preserves original spans and attaches only adjacent supported marks", "[tui][scanner]")
{
    for (auto mode : modes) {
        TextScanner scanner{"ä界\u0301\u036f\u202e\u0300\ufe0f�", {.mode = mode}};
        check_next(scanner, {.text = "ä", .width = 1, .single_codepoint = true, .codepoint = U'ä', .source_end = 2});
        check_next(scanner, {.text = "界\u0301\u036f", .column = 1, .width = 2, .source_begin = 2, .source_end = 9});
        check_next(scanner,
                   {.kind             = DisplayClusterKind::Replacement,
                    .text             = "�",
                    .column           = 3,
                    .width            = 1,
                    .single_codepoint = true,
                    .codepoint        = U'�',
                    .source_begin     = 12,
                    .source_end       = 14,
                    .generated        = true});
        check_next(scanner,
                   {.kind             = DisplayClusterKind::Replacement,
                    .text             = "�",
                    .column           = 4,
                    .width            = 1,
                    .single_codepoint = true,
                    .codepoint        = U'�',
                    .source_begin     = 14,
                    .source_end       = 17,
                    .generated        = true});
        check_next(scanner,
                   {.text             = "�",
                    .column           = 5,
                    .width            = 1,
                    .single_codepoint = true,
                    .codepoint        = U'�',
                    .source_begin     = 17,
                    .source_end       = 20});
        CHECK_FALSE(scanner.next());
        CHECK(scanner.column() == 6);
    }
}

TEST_CASE("TUI scanner replaces one malformed byte at a time", "[tui][scanner]")
{
    for (auto bytes : {"\xff"sv,
                       "\x80"sv,
                       "\xc0\xaf"sv,
                       "\xe0\x80\xaf"sv,
                       "\xed\xa0\x80"sv,
                       "\xf4\xbf\xbf\xbf"sv,
                       "\xe2\x82"sv,
                       "\xf0\xa0\xa0"sv}) {
        auto const input = std::string{bytes} + "Z";
        for (auto mode : modes) {
            TextScanner scanner{input, {.mode = mode}};
            for (std::size_t i = 0; i < bytes.size(); ++i) {
                check_next(scanner,
                           {.kind             = DisplayClusterKind::Replacement,
                            .text             = "�",
                            .column           = static_cast<int>(i),
                            .width            = 1,
                            .single_codepoint = true,
                            .codepoint        = U'�',
                            .source_begin     = i,
                            .source_end       = i + 1,
                            .generated        = true});
            }
            check_next(scanner,
                       {.text             = "Z",
                        .column           = static_cast<int>(bytes.size()),
                        .width            = 1,
                        .single_codepoint = true,
                        .codepoint        = U'Z',
                        .source_begin     = bytes.size(),
                        .source_end       = input.size()});
            CHECK_FALSE(scanner.next());
        }
    }
}

TEST_CASE("TUI scanner tabs advance to the next absolute stop in either mode", "[tui][scanner]")
{
    for (int origin : {0, 1, 5, 8, 9}) {
        for (auto mode : modes) {
            TextScanner scanner{
                "\t\t",
                {.mode = mode, .start_column = origin}
            };
            int column = origin;
            for (std::size_t i = 0; i < 2; ++i) {
                int const  width    = 8 - (column % 8);
                bool const expanded = mode == TextScanMode::SingleLine;
                auto const spaces   = std::string(static_cast<std::size_t>(width), ' ');
                check_next(scanner,
                           {.kind         = DisplayClusterKind::Tab,
                            .text         = expanded ? std::string_view{spaces} : "\t"sv,
                            .column       = column,
                            .width        = width,
                            .source_begin = i,
                            .source_end   = i + 1,
                            .generated    = expanded});
                column += width;
                CHECK(scanner.column() == column);
            }
            CHECK_FALSE(scanner.next());
        }
    }
}

TEST_CASE("TUI scanner normalizes display line breaks and permanently ends single lines", "[tui][scanner]")
{
    for (auto separator : {"\r"sv, "\n"sv, "\r\n"sv}) {
        auto const  input = std::string{separator} + "\t";
        TextScanner single{input, {.start_column = 7}};
        CHECK_FALSE(single.next());
        CHECK_FALSE(single.next());
        CHECK(single.column() == 7);

        TextScanner display{
            input,
            {.mode = TextScanMode::DisplaySanitization, .start_column = 7, .tab_width = 3}
        };
        check_next(display,
                   {.kind       = DisplayClusterKind::LineBreak,
                    .text       = "\n",
                    .column     = 7,
                    .source_end = separator.size(),
                    .generated  = separator != "\n"});
        CHECK(display.column() == 0);
        check_next(display,
                   {.kind         = DisplayClusterKind::Tab,
                    .text         = "\t",
                    .width        = 3,
                    .source_begin = separator.size(),
                    .source_end   = input.size()});
        CHECK(display.column() == 3);
        CHECK_FALSE(display.next());
    }
}

TEST_CASE("TUI scanner retains tab stops past the largest reportable column", "[tui][scanner]")
{
    constexpr auto limit = std::numeric_limits<int>::max();
    for (auto mode : modes) {
        TextScanner scanner{
            "界\t\t",
            {.mode = mode, .start_column = limit - 1}
        };
        check_next(scanner,
                   {.text             = "界",
                    .column           = limit - 1,
                    .width            = 2,
                    .single_codepoint = true,
                    .codepoint        = U'界',
                    .source_end       = 3});
        CHECK(scanner.column() == limit);
        for (std::size_t i = 3; i <= 4; ++i) {
            bool const expanded = mode == TextScanMode::SingleLine;
            check_next(scanner,
                       {.kind         = DisplayClusterKind::Tab,
                        .text         = expanded ? "        " : "\t",
                        .column       = limit,
                        .width        = 8,
                        .source_begin = i,
                        .source_end   = i + 1,
                        .generated    = expanded});
            CHECK(scanner.column() == limit);
        }
    }

    // Crossing a tab stop of INT_MAX with a wide glyph leaves us one cell past it.
    TextScanner display{
        "界\t",
        {.mode = TextScanMode::DisplaySanitization, .start_column = limit - 1, .tab_width = limit}
    };
    REQUIRE(display.next());
    check_next(display,
               {.kind         = DisplayClusterKind::Tab,
                .text         = "\t",
                .column       = limit,
                .width        = limit - 1,
                .source_begin = 3,
                .source_end   = 4});
}

TEST_CASE("TUI scanner defaults invalid options after fatal logging", "[tui][scanner]")
{
    jb::test::OperationalLogGuard logs;
    for (auto mode : modes) {
        TextScanner empty{"", {.mode = mode}};
        CHECK_FALSE(empty.next());
        CHECK_FALSE(empty.next());
    }
    REQUIRE(logs.capture->records().empty());

    TextScanner scanner{
        "\t\nZ",
        {.mode = static_cast<TextScanMode>(0xff), .start_column = -1, .tab_width = 0}
    };
    auto const records = logs.capture->records();
    REQUIRE(records.size() == 3);
    for (auto const& record : records) {
        CHECK(record.level == jb::core::LogLevel::Fatal);
    }
    check_next(scanner,
               {.kind = DisplayClusterKind::Tab, .text = "        ", .width = 8, .source_end = 1, .generated = true});
    CHECK_FALSE(scanner.next());
}

TEST_CASE("TUI scanner omits complete ESC and C1 functions and forbidden scalars", "[tui][scanner]")
{
    for (auto sequence : {"\x1b[2J"sv,
                          "\x9b?25l"sv,
                          "\u009b31m"sv,
                          "\x1b(B"sv,
                          "\x1b"
                          "7"sv,
                          "\x1b !0"sv,
                          "\x1b\\"sv,
                          "\x9c"sv,
                          "\u009c"sv,
                          "\b\0\x7f\u0085\u00ad\u2028\u2029\u202e"sv}) {
        check_envelope(sequence, true);
    }
    // A non-ASCII follower is not an ESC final.
    check_envelope("\x1b", true);

    for (auto truncated : {"\x1b"sv, "\x1b("sv, "\x1b[123;"sv, "\u009b;"sv, "\x9b?"sv}) {
        TextScanner scanner{truncated};
        CHECK_FALSE(scanner.next());
        CHECK_FALSE(scanner.next());
    }
}

TEST_CASE("TUI scanner consumes control strings through their own terminator", "[tui][scanner]")
{
    for (auto intro : {"\x1b]"sv,
                       "\x9d"sv,
                       "\u009d"sv,
                       "\x1bP"sv,
                       "\x90"sv,
                       "\u0090"sv,
                       "\x1bX"sv,
                       "\x98"sv,
                       "\u0098"sv,
                       "\x1b^"sv,
                       "\x9e"sv,
                       "\u009e"sv,
                       "\x1b_"sv,
                       "\x9f"sv,
                       "\u009f"sv}) {
        bool const osc     = intro == "\x1b]" || intro == "\x9d" || intro == "\u009d";
        // Ü and 界 contain continuation bytes in the C1 range. Ü specifically contains 0x9c.
        auto       payload = std::string{intro} + "titleÜ界\r\n\t\x1b[2J";
        if (osc) {
            check_envelope(payload + "\a", true);
        }
        else {
            payload += "\amore";
        }
        for (char const* terminator : {"\x1b\\", "\x9c", "\u009c"}) {
            check_envelope(payload + terminator, true);
        }
        check_envelope(payload, false);
        check_envelope(payload + "\x1b", false);
    }
}

TEST_CASE("TUI scanner makes bounded progress on arbitrary byte prefixes", "[tui][scanner]")
{
    // Exercise every possible follower of incomplete UTF-8 and terminal controls,
    // both as the last byte in the input and immediately before printable text.
    for (auto prefix :
         {""sv, "\xc2"sv, "\xe2\x82"sv, "\xf0\x9f\x8c"sv, "\x1b("sv, "\x1b["sv, "\x9d"sv, "\x1bPpayload\x1b"sv}) {
        for (unsigned byte = 0; byte <= 0xff; ++byte) {
            for (auto suffix : {""sv, "äZ"sv}) {
                auto input = std::string{prefix};
                input.push_back(static_cast<char>(byte));
                input.append(suffix);

                CAPTURE(prefix, byte, suffix);
                check_scan_invariants(input);
            }
        }
    }
}
