/// @file ini_file.hpp
/// @brief Reads INI-style key/value configuration files.
///
/// `IniFile` parses `key = value` entries without section support. Use
/// dot-namespaced keys when grouping related settings, and construct an
/// instance from the path to the configuration file:
///
/// \code{.cpp}
/// jb::core::IniFile config{"app.ini"};
/// if (!config.ok()) {
///     // Handle config.error().
/// }
///
/// const auto host = config.value_or("server.host", "localhost");
/// const auto workers = config.integer_or("server.workers", 4);
/// if (workers) {
///     // Use *workers.value.
/// }
/// \endcode
///
/// Repeated keys retain all values in file order. The single-value accessors
/// return the last value:
///
/// \code{.cpp}
/// if (auto const* priorities = config.values("queue.priority")) {
///     for (auto const& priority : *priorities) {
///         // Process each value in file order.
///     }
/// }
/// \endcode
///
/// Typed accessors return `IniValueResult<T>`. They distinguish a missing or
/// invalid value from a successful conversion through `value` and `error`:
///
/// \code{.cpp}
/// const auto timeout = config.interval("server.timeout");
/// if (timeout) {
///     // Use *timeout.value.
/// } else {
///     // Handle timeout.error.
/// }
/// \endcode
///
/// An `include` entry parses another file at that point in file order.
/// Relative paths are resolved from the including file, and glob patterns are
/// supported:
///
/// \code{.ini}
/// # app.ini
/// include = conf/defaults.ini
/// include = conf.d/*.ini
/// server.host = example.test
/// \endcode
///
/// Full-line comments beginning with `#` or `;` are ignored. Inline comments
/// after values are preserved, and include cycles or file and parse errors are
/// reported through `ok()` and `error()`. Use `from_text()` to parse already
/// loaded input without filesystem access; text input does not allow includes.
#pragma once

#include "event_loop_types.hpp"
#include "utils.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jb::core {

/// Result type returned by typed INI accessors.
template <typename T>
using IniValueResult = ValueResult<T>;

/// INI-style configuration file without section support.
///
/// The parser accepts `key = value` lines, `#` and `;` full-line comments, and repeated
/// keys. Repeated keys preserve insertion order; single-value accessors return the last
/// value. `include = path` lines parse another INI file, or files matched by a glob
/// pattern, at that point in file order. Relative include paths are resolved from the
/// file that contains the include statement, and include cycles are rejected. Inline
/// comments after values are not stripped. Floating point values are parsed
/// locale-independently. Section headers are intentionally unsupported; callers should
/// use dot-namespaced keys such as `queue.priority`.
class IniFile {
public:
    using map_type       = std::map<std::string, std::vector<std::string>>;
    using iterator       = map_type::const_iterator;
    using const_iterator = map_type::const_iterator;

    /// Reads and parses an INI file from `path`.
    ///
    /// File I/O and parse errors are stored in `error()` and reported by `ok()`.
    explicit IniFile(std::filesystem::path const& path);

    /// Parses already loaded INI text without accessing the filesystem.
    ///
    /// Keys and values are copied, so `text` need not outlive the result. Include
    /// directives are rejected, including empty ones. Parse failures are reported
    /// through `ok()` and `error()` with a line number and fixed, value-free reason.
    [[nodiscard]] static auto from_text(std::string_view text) -> IniFile;

    /// Returns true when the file was opened and parsed successfully.
    auto ok() const noexcept -> bool { return _error.empty(); }

    /// Returns the file I/O or parse error, or an empty string on success.
    auto error() const noexcept -> std::string_view { return _error; }

    /// Returns true when no keys were parsed.
    auto empty() const noexcept -> bool { return _values.empty(); }

    /// Returns the number of unique parsed keys.
    auto size() const noexcept -> std::size_t { return _values.size(); }

    /// Returns true when `key` exists.
    auto contains(std::string_view key) const -> bool;

    /// Returns an iterator to the first key.
    auto begin() const noexcept -> const_iterator { return _values.begin(); }

    /// Returns the past-the-end iterator.
    auto end() const noexcept -> const_iterator { return _values.end(); }

    /// Finds `key` and returns `end()` when it does not exist.
    auto find(std::string_view key) const -> const_iterator;

    /// Returns the one-based line of `key`'s zero-based occurrence in text passed to `from_text()`.
    /// Returns std::nullopt for missing occurrences and configurations parsed from files.
    auto line_number(std::string_view key, std::size_t occurrence = 0) const -> std::optional<std::size_t>;

    /// Returns all values for `key` in file order, or nullptr when the key is missing.
    auto values(std::string_view key) const -> std::vector<std::string> const*;

    /// Returns the last value for `key`, or std::nullopt when the key is missing.
    auto value(std::string_view key) const -> std::optional<std::string_view>;

    /// Returns the last value for `key`, or `default_value` when the key is missing.
    auto value_or(std::string_view key, std::string_view default_value) const -> std::string;

    /// Returns the last value for `key` converted to an integer.
    auto integer(std::string_view key) const -> IniValueResult<long long>;

    /// Returns the converted integer value, or `default_value` when the key is missing.
    auto integer_or(std::string_view key, long long default_value) const -> IniValueResult<long long>;

    /// Returns the last value for `key` converted to a finite floating point value.
    auto floating_point(std::string_view key) const -> IniValueResult<double>;

    /// Returns the converted floating point value, or `default_value` when the key is missing.
    auto floating_point_or(std::string_view key, double default_value) const -> IniValueResult<double>;

    /// Returns the last value for `key` converted to a boolean.
    ///
    /// y, yes, true, on and 1 are true; all other values are false.
    auto boolean(std::string_view key) const -> IniValueResult<bool>;

    /// Returns the converted boolean value, or `default_value` when the key is missing.
    auto boolean_or(std::string_view key, bool default_value) const -> IniValueResult<bool>;

    /// Returns the last value for `key` converted to a time interval.
    ///
    /// Intervals are non-negative integer values with one suffix: s, m, h or d.
    auto interval(std::string_view key) const -> IniValueResult<Duration>;

    /// Returns the converted interval value, or `default_value` when the key is missing.
    auto interval_or(std::string_view key, Duration default_value) const -> IniValueResult<Duration>;

private:
    IniFile() = default;

    auto parse(std::filesystem::path const& path, std::vector<std::filesystem::path>& include_stack) -> bool;
    auto parse_text(std::string_view text) -> void;

    map_type                                                     _values;
    std::map<std::string, std::vector<std::size_t>, std::less<>> _line_numbers;
    std::string                                                  _error;
};

} // namespace jb::core
