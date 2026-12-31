#include "project/contexts.hpp"

#include <algorithm>
#include <map>

namespace rudo {
namespace {

bool is_hidden(const fs::path& relative) {
    return std::any_of(relative.begin(), relative.end(), [](const fs::path& part) { return to_utf8(part).starts_with("."); });
}

}  // namespace

Result<std::string> read_context(const std::string& name, const fs::path& folder) {
    const auto problem = [&](const std::string& msg) { return fail("context `" + name + "`: " + msg); };
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return problem("folder not found: `" + to_utf8(folder) + "`");

    std::map<std::string, fs::path> files;  // sorted by their path inside the folder
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path relative = it->path().lexically_relative(folder);
        if (it->is_regular_file() && !is_hidden(relative)) files[to_generic_utf8(relative)] = it->path();
    }
    if (ec) return problem("cannot read it: " + ec.message());
    if (files.empty()) return problem("the folder is empty");

    std::string out = "Context:\n";
    for (const auto& [relative, path] : files) {
        std::optional<std::string> content = read_file(path);
        if (!content) return problem("cannot read `" + relative + "`");
        if (content->find('\0') != std::string::npos) return problem("`" + relative + "` is not a text file");
        std::erase(*content, '\r');
        out += "\n## " + relative + "\n" + *content + "\n";
        if (out.size() > kMaxContextBytes) return problem("exceeds 1 MiB");
    }
    return out + "\n---\n\n";
}

}  // namespace rudo
