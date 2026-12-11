#include "unicode_priv.hpp"

#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

using namespace std::string_view_literals;
using jb::tui::detail::append_utf8;
using jb::tui::detail::codepoint_width;
using jb::tui::detail::decode_one;
using jb::tui::detail::validate_display_cluster;

TEST_CASE("TUI UTF-8 decodes one bounded scalar and encodes canonical bytes", "[tui][unicode]")
{
    for (auto text : {"A"sv,
                      "é"sv,
                      "界"sv,
                      "😀"sv,
                      "\xdf\xbf"sv,
                      "\xe0\xa0\x80"sv,
                      "\xed\x9f\xbf"sv,
                      "\xee\x80\x80"sv,
                      "\xf0\x90\x80\x80"sv,
                      "\xf4\x8f\xbf\xbf"sv}) {
        CAPTURE(text);
        auto const scalar = decode_one(text);
        REQUIRE(scalar);
        CHECK(scalar->bytes == text.size());

        // End each truncated prefix at the allocation boundary so ASan can detect an overread.
        for (std::size_t length = 0; length < text.size(); ++length) {
            auto prefix = std::make_unique<char[]>(length);
            text.copy(prefix.get(), length);
            CHECK_FALSE(decode_one(std::string_view{prefix.get(), length}));
        }

        std::string out{"prefix"};
        append_utf8(scalar->value, out);
        CHECK(out == "prefix" + std::string{text});
    }

    auto const first = decode_one("界\xff");
    REQUIRE(first);
    CHECK(first->value == U'界');
    CHECK(first->bytes == 3);
    auto const nul = decode_one("\0"sv);
    REQUIRE(nul);
    CHECK(nul->value == 0);
}

TEST_CASE("TUI UTF-8 rejects invalid prefixes, overlong values and non-scalars", "[tui][unicode]")
{
    for (auto text : {""sv,
                      "\x80"sv,
                      "\xc0\x80"sv,
                      "\xc1\xbf"sv,
                      "\xe0\x80\xaf"sv,
                      "\xf0\x80\x80\xaf"sv,
                      "\xc2!"sv,
                      "\xe1\x80!"sv,
                      "\xf1\x80\x80!"sv,
                      "\xed\xa0\x80"sv,
                      "\xed\xbf\xbf"sv,
                      "\xf4\x90\x80\x80"sv,
                      "\xf5\x80\x80\x80"sv,
                      "\xff"sv}) {
        CHECK_FALSE(decode_one(text));
    }

    for (char32_t value : {0, 9, 10, 0x1b, 0x7f, 0x80, 0x9b, 0x9f, 0x2028, 0x2029, 0xd800, 0xdfff, 0x110000}) {
        CAPTURE(static_cast<unsigned>(value));
        CHECK(codepoint_width(value) == -1);
        std::string out;
        append_utf8(value, out);
        CHECK(out == "�");
    }
}

TEST_CASE("TUI format controls decode but cannot become display text", "[tui][unicode]")
{
    // Include controls with positive libc widths as well as zero-width controls.
    // Checking the encoder also exercises the rejection in the initial C locale.
    for (auto text : {"\u00ad"sv,     "\u0600"sv,     "\u0605"sv,     "\u061c"sv,     "\u06dd"sv,     "\u070f"sv,
                      "\u0890"sv,     "\u0891"sv,     "\u08e2"sv,     "\u180e"sv,     "\u200d"sv,     "\u202e"sv,
                      "\u2064"sv,     "\u2066"sv,     "\ufeff"sv,     "\ufff9"sv,     "\ufffa"sv,     "\ufffb"sv,
                      "\U000110bd"sv, "\U000110cd"sv, "\U00013430"sv, "\U0001343f"sv, "\U0001bca0"sv, "\U0001d17a"sv,
                      "\U000e0001"sv, "\U000e0020"sv, "\U000e007f"sv}) {
        auto const scalar = decode_one(text);
        REQUIRE(scalar);
        CAPTURE(static_cast<unsigned>(scalar->value));
        CHECK(codepoint_width(scalar->value) == -1);
        CHECK(validate_display_cluster(text) == -1);

        std::string out;
        append_utf8(scalar->value, out);
        CHECK(out == "�");
    }

    // Neighbors of soft hyphen and the annotation controls remain encodable.
    for (auto text : {"\u00ac"sv, "\u00ae"sv, "\ufffc"sv, "\U0001342f"sv}) {
        auto const scalar = decode_one(text);
        REQUIRE(scalar);
        std::string out;
        append_utf8(scalar->value, out);
        CHECK(out == text);
    }
    CHECK(validate_display_cluster("\u00ac") == 1);
    CHECK(validate_display_cluster("\u00ae") == 1);
}

TEST_CASE("TUI cluster width comes from one printable base", "[tui][unicode]")
{
    for (auto ch : std::u32string_view{U" ~é┌─┐│└┘╔═╗║╚╝╭╮╰╯�"}) {
        CHECK(codepoint_width(ch) == 1);
    }
    CHECK(codepoint_width(U'界') == 2);
    CHECK(codepoint_width(U'…') == 1);
    CHECK(validate_display_cluster("…") == 1);
    CHECK(codepoint_width(U'\u0301') == 0);
    CHECK(validate_display_cluster("e\u0301\u0327") == 1);
    CHECK(validate_display_cluster("界\u0301") == 2);

    for (auto text : {""sv,
                      "\u0301"sv,
                      "ab"sv,
                      "a\u0301b"sv,
                      "a\0"sv,
                      "a\x1b"sv,
                      "a\xcc"sv,
                      "\u200d"sv,
                      "a\u200d"sv,
                      "a\ufe0f"sv,
                      "a\u200b"sv,
                      "👩‍💻"sv}) {
        CHECK(validate_display_cluster(text) == -1);
    }
}
