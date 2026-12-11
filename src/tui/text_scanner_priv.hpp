#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace jb::tui::detail {

enum class TextScanMode : std::uint8_t {
    SingleLine,
    DisplaySanitization
};

struct TextScannerOptions {
    TextScanMode mode         = TextScanMode::SingleLine;
    int          start_column = 0;
    int          tab_width    = 8;
};

enum class DisplayClusterKind : std::uint8_t {
    Text,
    Tab,
    LineBreak,
    Replacement
};

struct DisplayCluster {
    DisplayClusterKind kind = DisplayClusterKind::Text;
    std::string_view   text;
    int                column           = 0; ///< Absolute column before emission, saturated at INT_MAX.
    int                width            = 0;
    bool               single_codepoint = false;
    char32_t           codepoint        = U'\0'; ///< Set for a single printable scalar or replacement.
    std::size_t        source_begin     = 0;
    std::size_t        source_end       = 0;     ///< Exclusive byte offset in the original input.
    bool               generated        = false; ///< The text was synthesized from the source span.
};

/// Scans caller-owned input, which must stay alive and unmodified for the scan.
/// SingleLine expands tabs and ends at CR/LF. DisplaySanitization preserves tabs
/// and emits one LF for each CR, LF or CRLF, resetting the column.
class TextScanner {
public:
    /// Invalid options log fatal errors. If logging returns, each invalid field uses its default.
    explicit TextScanner(std::string_view input, TextScannerOptions options = {});
    TextScanner(TextScanner const&)                    = delete;
    auto operator=(TextScanner const&) -> TextScanner& = delete;

    /// A returned text view is valid until the next next() call or scanner destruction.
    /// After exhaustion or a SingleLine boundary, every call returns nullopt.
    [[nodiscard]] auto next() -> std::optional<DisplayCluster>;

    [[nodiscard]] auto column() const noexcept -> int { return _column; }

private:
    void expand_tab(DisplayCluster& cluster);
    void advance_column(int width);

    std::string_view _input;
    TextScanMode     _mode;
    int              _tab_width;
    int              _column;
    int              _tab_offset; ///< True column modulo tab width, including after _column saturates.
    std::size_t      _cursor = 0;
    std::string      _spaces;
};

} // namespace jb::tui::detail
