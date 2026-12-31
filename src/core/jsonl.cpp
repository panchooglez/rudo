#include "core/jsonl.hpp"

namespace rudo {

std::size_t complete_prefix_length(std::string_view contents) {
    const std::size_t nl = contents.rfind('\n');
    return nl == std::string_view::npos ? 0 : nl + 1;
}

}  // namespace rudo
