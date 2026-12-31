#include "project/layout.hpp"

#include <algorithm>

namespace rudo {

fs::path recording_for(const fs::path& cases) { return cases.parent_path() / "recordings" / cases.filename(); }

FlowPaths ProjectLayout::flow(const std::string& name) const {
    FlowPaths paths;
    paths.name = name;
    paths.flow = flows() / from_utf8(name + ".flow");
    paths.cases = root_ / "tests" / from_utf8(name + ".jsonl");
    paths.recording = recording_for(paths.cases);
    paths.inputs = root_ / "inputs";
    paths.results = results();
    return paths;
}

std::vector<FlowPaths> ProjectLayout::all_flows() const {
    std::vector<FlowPaths> found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(flows(), ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file() || it->path().extension() != ".flow") continue;
        fs::path relative = it->path().lexically_relative(flows());
        relative.replace_extension();
        found.push_back(flow(to_generic_utf8(relative)));
    }
    std::sort(found.begin(), found.end(), [](const FlowPaths& a, const FlowPaths& b) { return a.name < b.name; });
    return found;
}

}  // namespace rudo
