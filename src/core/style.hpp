// style.hpp · colour for the text people read. Off by default: whoever writes to a terminal turns it on.
#pragma once

#include <string>
#include <string_view>

namespace rudo {

struct Style {
    bool on = false;

    std::string bold(std::string_view s) const { return with("1", s); }
    std::string dim(std::string_view s) const { return with("2", s); }
    std::string red(std::string_view s) const { return with("31", s); }
    std::string green(std::string_view s) const { return with("32", s); }
    std::string yellow(std::string_view s) const { return with("33", s); }
    std::string cyan(std::string_view s) const { return with("36", s); }

private:
    std::string with(std::string_view code, std::string_view s) const {
        if (!on || s.empty()) return std::string(s);
        return "\x1b[" + std::string(code) + "m" + std::string(s) + "\x1b[0m";
    }
};

// They always go with a word that says the same, for those who do not see them.
inline constexpr std::string_view kGood = "✓", kBad = "✗", kWarn = "!", kUnknown = "?", kNothing = "-";

}  // namespace rudo
