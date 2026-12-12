#include "text.hpp"

#include "text_scanner_priv.hpp"

#include <string>
#include <string_view>

namespace jb::tui {

auto TextSanitizer::sanitize_for_display(std::string_view text) -> std::string
{
    std::string result;
    result.reserve(text.size());

    detail::TextScanner scanner{text, {.mode = detail::TextScanMode::DisplaySanitization}};
    while (auto cluster = scanner.next()) {
        // The next scan can invalidate the borrowed text.
        result.append(cluster->text);
    }
    return result;
}

} // namespace jb::tui
