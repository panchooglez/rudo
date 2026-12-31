// text.hpp · small text helpers shared by every module.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace rudo {

inline constexpr std::string_view kSpaces = " \t\r\n";

bool is_blank(std::string_view s);
std::string_view trim(std::string_view s);
std::string to_lower(std::string_view s);  // ASCII only

// Letters, digits and `_`, not starting with a digit: the names of steps, programs, contexts…
bool is_identifier(std::string_view s);

std::string join(const std::vector<std::string>& parts, std::string_view separator = ", ");

// How many bytes the UTF-8 character at `at` takes; 0 if there is no valid one.
std::size_t utf8_character(std::string_view s, std::size_t at);
// Where the first byte that is not valid UTF-8 is, or npos.
std::size_t find_invalid_utf8(std::string_view s);
// Without the byte order mark that some Windows programs write at the beginning.
std::string_view without_bom(std::string_view s);

// The first characters that fit in `limit` bytes (with "…" if something was cut) without trailing spaces.
std::string clip(std::string_view s, std::size_t limit);

// How many columns a UTF-8 text takes on the screen (one per character), and the text filled up to `width`.
std::size_t display_width(std::string_view s);
std::string pad_right(std::string_view s, std::size_t width);
std::string pad_left(std::string_view s, std::size_t width);
// The first characters that fit in `width` columns, ending in "…" if something was cut.
std::string fit(std::string_view s, std::size_t width);

// "8.4 s", "1 min 58 s", "2 h 5 min".
std::string duration(double seconds);

// The lines of a text, without their `\n` or `\r\n`.
std::vector<std::string_view> split_lines(std::string_view text);

// "1 input", "3 inputs".
std::string counted(long long n, std::string_view one, std::string_view many);

}  // namespace rudo
