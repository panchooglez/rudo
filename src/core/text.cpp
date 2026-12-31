#include "core/text.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace rudo {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool starts_character(char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }  // UTF-8
bool is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '_'; }

}  // namespace

bool is_blank(std::string_view s) { return s.find_first_not_of(kSpaces) == std::string_view::npos; }

std::string_view trim(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) return {};
    return s.substr(first, s.find_last_not_of(kSpaces) - first + 1);
}

std::string to_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool is_identifier(std::string_view s) { return !s.empty() && !is_digit(s[0]) && std::all_of(s.begin(), s.end(), is_word); }

std::string join(const std::vector<std::string>& parts, std::string_view separator) {
    std::string out;
    for (const std::string& part : parts) {
        if (&part != &parts.front()) out += separator;
        out += part;
    }
    return out;
}

std::size_t utf8_character(std::string_view s, std::size_t at) {
    const auto byte = [&](std::size_t i) { return at + i < s.size() ? static_cast<unsigned char>(s[at + i]) : 0u; };
    const unsigned first = byte(0);
    if (first < 0x80) return at < s.size() ? 1 : 0;
    const std::size_t length = first >= 0xC2 && first <= 0xDF ? 2 : first >= 0xE0 && first <= 0xEF ? 3 : first >= 0xF0 && first <= 0xF4 ? 4 : 0;
    // The second byte has a narrower range after some first bytes: no overlong forms, surrogates or values over U+10FFFF.
    const unsigned low = first == 0xE0 ? 0xA0 : first == 0xF0 ? 0x90 : 0x80;
    const unsigned high = first == 0xED ? 0x9F : first == 0xF4 ? 0x8F : 0xBF;
    if (length == 0 || byte(1) < low || byte(1) > high) return 0;
    for (std::size_t i = 2; i < length; ++i) {
        if ((byte(i) & 0xC0) != 0x80) return 0;
    }
    return length;
}

std::size_t find_invalid_utf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t length = utf8_character(s, i);
        if (length == 0) return i;
        i += length;
    }
    return std::string_view::npos;
}

std::string_view without_bom(std::string_view s) {
    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    return s.starts_with(kBom) ? s.substr(kBom.size()) : s;
}

std::string clip(std::string_view s, std::size_t limit) {
    if (s.size() > limit) {
        while (limit > 0 && !starts_character(s[limit])) --limit;
        return std::string(s.substr(0, limit)) + "…";
    }
    std::string out(s);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

std::size_t display_width(std::string_view s) { return static_cast<std::size_t>(std::count_if(s.begin(), s.end(), starts_character)); }

std::string pad_right(std::string_view s, std::size_t width) {
    const std::size_t used = display_width(s);
    return std::string(s) + std::string(used < width ? width - used : 0, ' ');
}

std::string pad_left(std::string_view s, std::size_t width) {
    const std::size_t used = display_width(s);
    return std::string(used < width ? width - used : 0, ' ') + std::string(s);
}

std::string fit(std::string_view s, std::size_t width) {
    if (display_width(s) <= width) return std::string(s);
    std::size_t end = 0;
    for (std::size_t characters = 0; end < s.size(); ++end) {
        if (starts_character(s[end]) && ++characters == width) break;
    }
    return width ? std::string(s.substr(0, end)) + "…" : std::string();
}

std::string duration(double seconds) {
    if (seconds < 59.95) return std::format("{:.1f} s", seconds);
    const long long whole = std::llround(seconds);
    if (whole < 3600) return std::format("{} min {} s", whole / 60, whole % 60);
    return std::format("{} h {} min", whole / 3600, whole % 3600 / 60);
}

std::vector<std::string_view> split_lines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        lines.push_back(line);
    }
    return lines;
}

std::string counted(long long n, std::string_view one, std::string_view many) {
    return std::to_string(n) + " " + std::string(n == 1 ? one : many);
}

}  // namespace rudo
