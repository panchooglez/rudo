#include "core/version.hpp"

#include <array>
#include <charconv>

#include "core/text.hpp"

namespace rudo {
namespace {

using Numbers = std::array<int, 3>;

// "0.4" → {0, 4, 0}. Empty if it is not two or three numbers separated by dots.
std::optional<Numbers> parse_version(std::string_view text) {
    Numbers numbers{};
    std::size_t count = 0;
    const char* at = text.data();
    const char* const end = at + text.size();
    for (; count < numbers.size(); ++count) {
        const auto [next, error] = std::from_chars(at, end, numbers[count]);
        if (error != std::errc() || numbers[count] < 0) return std::nullopt;
        at = next;
        if (at == end) return count >= 1 ? std::optional(numbers) : std::nullopt;
        if (*at++ != '.') return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace

std::string_view rudo_version() { return RUDO_VERSION; }

std::optional<std::string> version_problem(std::string_view requirement, std::string_view version) {
    const std::string_view text = trim(requirement);
    const auto minimum = text.starts_with(">=") ? parse_version(trim(text.substr(2))) : std::nullopt;
    if (!minimum) return "`rudo` must be a minimum version, such as \">=0.4\"";
    const auto actual = parse_version(version);
    if (actual && *actual >= *minimum) return std::nullopt;
    return "this project needs rudo " + std::string(text) + " and this is " + std::string(version);
}

}  // namespace rudo
