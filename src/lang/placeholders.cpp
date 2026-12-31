#include "lang/placeholders.hpp"

#include "core/text.hpp"
#include "lang/refs.hpp"

namespace rudo {
namespace {

struct Position {
    int line = 0, col = 0;
};

// Where the byte `offset` of a text falls in the file. Exact in multi-line texts; in a quoted
// string (which may have escapes) it is the start of the string.
Position position_in_file(const Token& text, std::size_t offset) {
    if (text.kind != Tok::Text) return {text.line, text.col};
    Position at{text.text_line, text.text_col};
    for (const char c : std::string_view(text.text).substr(0, offset)) {
        if (c == '\n') {
            ++at.line;
            at.col = 1;
        } else {
            ++at.col;
        }
    }
    return at;
}

bool is_literal_brace(const std::string& text, std::size_t i) { return i + 1 < text.size() && text[i + 1] == text[i]; }

// Does it use {item} or {item.field}?
bool names_item(const std::string& name) { return name == "item" || name.starts_with("item."); }

}  // namespace

Placeholders scan_placeholders(SyntaxReader& reader, const Token& token, const SharedTexts& shared, const std::string& what) {
    Placeholders found;
    const std::string& text = token.text;
    const auto error = [&](std::size_t offset, const std::string& msg) {
        const Position at = position_in_file(token, offset);
        reader.error(at.line, at.col, msg);
    };
    for (std::size_t i = text.find_first_of("{}"); i != std::string::npos; i = text.find_first_of("{}", i)) {
        if (is_literal_brace(text, i)) {
            i += 2;
            continue;
        }
        if (text[i] == '}') {
            error(i, "stray `}` brace: for a literal brace write }}");
            ++i;
            continue;
        }
        const std::size_t close = text.find('}', i);
        if (close == std::string::npos) {
            error(i, "unclosed `{` brace: for a literal brace write {{");
            break;
        }
        const std::string name = text.substr(i + 1, close - i - 1);
        found.input |= name == "input";
        found.item |= names_item(name);
        if (is_field_reference(name)) {
            const Position at = position_in_file(token, i);
            found.refs.push_back({name, at.line, at.col});
        } else if (name != "input" && name != "item" && !shared.contains(name)) {
            error(i, "`{" + clip(name, 30) + "}` is not a valid placeholder: " + what +
                         " only accepts {input}, {item}, {step.field} and the texts declared with `text` (for literal braces write {{ and }})");
        }
        i = close + 1;
    }
    return found;
}

std::string expand_shared_texts(const std::string& text, const SharedTexts& shared) {
    if (shared.empty()) return text;
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t close = text[i] == '{' && !is_literal_brace(text, i) ? text.find('}', i) : std::string::npos;
        const auto it = close == std::string::npos ? shared.end() : shared.find(text.substr(i + 1, close - i - 1));
        if (it != shared.end()) {
            out += it->second;
            i = close + 1;
        } else if ((text[i] == '{' || text[i] == '}') && is_literal_brace(text, i)) {
            out.append(text, i, 2);
            i += 2;
        } else {
            out += text[i++];
        }
    }
    return out;
}

}  // namespace rudo
