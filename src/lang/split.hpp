// split.hpp · divides a long text into chunks that fit in a small model.
//
// Cuts by paragraphs (blank lines); a paragraph longer than the limit is cut by lines or
// sentences and, as a last resort, wherever it falls (never inside a UTF-8 character). The chunks
// are consecutive: together they are the whole text.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace rudo {

// Chunks of at most `limit` bytes (`limit` >= 4). An empty text gives none.
std::vector<std::string> split_text(std::string_view text, std::size_t limit);

}  // namespace rudo
