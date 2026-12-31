// jsonl.hpp · append-only files with one JSON object per line (output, traces, measurements).
//
// A line counts once it ends in '\n': if a crash left it half written, it is ignored.
#pragma once

#include <cstddef>
#include <string_view>

#include "core/json.hpp"

namespace rudo {

// The position right after the last '\n': complete lines end here.
std::size_t complete_prefix_length(std::string_view contents);

// Calls `f(const Json&)` for every complete line that is valid JSON; the rest are skipped.
template <class F>
void for_each_json_line(std::string_view contents, F&& f) {
    contents = contents.substr(0, complete_prefix_length(contents));
    while (!contents.empty()) {
        const std::size_t nl = contents.find('\n');
        std::string_view line = contents.substr(0, nl);
        contents.remove_prefix(nl + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (const auto json = parse(line)) f(*json);
    }
}

}  // namespace rudo
