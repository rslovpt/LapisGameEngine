#pragma once
// Small text-parsing helpers shared by the file loaders and settings readers.
//
// Numbers are parsed with std::from_chars: locale-independent (a decimal
// comma locale can't break scene files), non-throwing (no exceptions for
// control flow) and allocation-free.

#include <cerrno>
#include <charconv>
#include <clocale>
#include <cstdlib>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace Lapis {

constexpr bool IsBlank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

constexpr std::string_view Trim(std::string_view s) {
    while (!s.empty() && IsBlank(s.front())) s.remove_prefix(1);
    while (!s.empty() && IsBlank(s.back())) s.remove_suffix(1);
    return s;
}

// Splits off the next blank-separated token (empty when none is left).
constexpr std::string_view NextToken(std::string_view& s) {
    size_t i = 0;
    while (i < s.size() && IsBlank(s[i])) ++i;
    size_t j = i;
    while (j < s.size() && !IsBlank(s[j])) ++j;
    const std::string_view token = s.substr(i, j - i);
    s.remove_prefix(j);
    return token;
}

namespace Detail {
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    constexpr bool HasFloatFromChars = true;   // MSVC, libstdc++ 11+, recent libc++
#else
    constexpr bool HasFloatFromChars = false;  // older libc++: floating-point from_chars is missing
#endif

    // Fallback for standard libraries without floating-point from_chars:
    // strtod on a copy that uses the current locale's decimal point, so the
    // result still doesn't depend on the locale. Plain decimal notation only.
    template <typename T>
    bool ParseFloatFallback(std::string_view text, T& out) {
        char buf[128];
        if (text.size() >= sizeof(buf)) return false;
        const char point = *std::localeconv()->decimal_point;
        for (size_t i = 0; i < text.size(); ++i) {
            const char c = text[i];
            const bool ok = (c >= '0' && c <= '9') || c == '-' || c == '+' || c == 'e' || c == 'E' || c == '.';
            if (!ok) return false;
            buf[i] = c == '.' ? point : c;
        }
        buf[text.size()] = '\0';
        char* end = nullptr;
        errno = 0;
        const double value = std::strtod(buf, &end);
        if (end != buf + text.size() || errno == ERANGE) return false;
        out = static_cast<T>(value);
        return true;
    }
} // namespace Detail

// Parses all of `text` (surrounding blanks and a leading '+' allowed) as a
// number. On failure (including out-of-range values) returns false and
// leaves `out` unchanged.
template <typename T>
bool ParseNumber(std::string_view text, T& out) {
    static_assert(std::is_arithmetic_v<T> && !std::is_same_v<T, bool>, "ParseNumber needs a number type");
    text = Trim(text);
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    if (text.empty()) return false;
    if constexpr (std::is_floating_point_v<T> && !Detail::HasFloatFromChars) {
        return Detail::ParseFloatFallback(text, out);
    } else {
        T value{};
        const char* end = text.data() + text.size();
        const auto [ptr, ec] = std::from_chars(text.data(), end, value);
        if (ec != std::errc() || ptr != end) return false;
        out = value;
        return true;
    }
}

template <typename T>
T ParseNumberOr(std::string_view text, T fallback) {
    T value = fallback;
    return ParseNumber(text, value) ? value : fallback;
}

// Calls fn(line, lineNumber) for each line of `text` (without the line break
// or a trailing '\r'). Stops early when fn returns false; returns whether it
// went through every line.
template <typename F>
bool ForEachLine(std::string_view text, F&& fn) {
    int number = 0;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (!fn(line, ++number)) return false;
    }
    return true;
}

} // namespace Lapis
