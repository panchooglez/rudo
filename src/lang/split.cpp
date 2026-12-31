#include "lang/split.hpp"

namespace rudo {

namespace {

// The end of the longest prefix of at most `limit` bytes that does not break a UTF-8 character.
std::size_t utf8_cut(std::string_view s, std::size_t limit) {
    std::size_t cut = limit;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    return cut == 0 ? limit : cut;
}

// How much of `rest` (longer than `limit`) goes into the next chunk.
std::size_t cut_point(std::string_view rest, std::size_t limit) {
    const std::size_t hard = utf8_cut(rest, limit);
    std::size_t at = rest.rfind('\n', hard - 1);
    if (at == std::string_view::npos || at < hard / 3) at = rest.rfind(". ", hard - 1);
    if (at == std::string_view::npos || at < hard / 3) return hard;
    return at + 1;  // the line break or the period stays in the previous chunk
}

}  // namespace

std::vector<std::string> split_text(std::string_view text, std::size_t limit) {
    std::vector<std::string> parts;
    std::string current;
    const auto add = [&](std::string_view piece) {
        if (!current.empty() && current.size() + piece.size() > limit) {
            parts.push_back(std::move(current));
            current.clear();
        }
        current += piece;
    };
    while (!text.empty()) {
        std::size_t end = text.find("\n\n");
        end = end == std::string_view::npos ? text.size() : end + 2;  // the separator goes with its paragraph
        std::string_view paragraph = text.substr(0, end);
        text.remove_prefix(end);
        while (paragraph.size() > limit) {
            const std::size_t at = cut_point(paragraph, limit);
            add(paragraph.substr(0, at));
            paragraph.remove_prefix(at);
        }
        if (!paragraph.empty()) add(paragraph);
    }
    if (!current.empty()) parts.push_back(std::move(current));
    return parts;
}

}  // namespace rudo
