#include "runtime/process.hpp"

namespace rudo {

std::string windows_command_line(const std::string& program, const std::vector<std::string>& args) {
    const auto quote = [](const std::string& a) {
        if (!a.empty() && a.find_first_of(" \t\n\v\"") == std::string::npos) return a;
        std::string out = "\"";
        std::size_t backslashes = 0;
        for (const char c : a) {
            if (c == '\\') {
                ++backslashes;
                continue;
            }
            if (c == '"') {
                out.append(backslashes * 2 + 1, '\\');
                out += '"';
            } else {
                out.append(backslashes, '\\');
                out += c;
            }
            backslashes = 0;
        }
        out.append(backslashes * 2, '\\');  // trailing backslashes are doubled so they do not escape the closing quote
        out += '"';
        return out;
    };
    std::string line = quote(program);
    for (const std::string& a : args) line += " " + quote(a);
    return line;
}

}  // namespace rudo
