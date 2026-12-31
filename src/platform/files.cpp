#include "platform/files.hpp"

#include <algorithm>

namespace rudo {

Result<std::unique_ptr<Source>> FileSource::open(const fs::path& input) {
    auto source = std::make_unique<FileSource>();
    std::error_code ec;
    if (fs::is_regular_file(input, ec)) {
        source->paths_.push_back(input);
        return source;
    }
    if (!fs::is_directory(input, ec)) return fail("Not found: `" + to_utf8(input) + "` (expected a folder or a file).");
    for (const auto& entry : fs::directory_iterator(input, ec)) {
        if (entry.is_regular_file() && !to_utf8(entry.path().filename()).starts_with(".")) source->paths_.push_back(entry.path());
    }
    if (ec) return fail("Cannot read folder `" + to_utf8(input) + "`: " + ec.message());
    if (source->paths_.empty()) return fail("There are no inputs in `" + to_utf8(input) + "`.");
    std::sort(source->paths_.begin(), source->paths_.end(),
              [](const fs::path& a, const fs::path& b) { return to_utf8(a.filename()) < to_utf8(b.filename()); });
    return source;
}

Result<std::optional<Input>> FileSource::next() {
    if (next_ >= paths_.size()) return std::nullopt;
    const fs::path& path = paths_[next_++];
    std::optional<std::string> text = read_file(path);
    if (!text) return fail("Cannot read `" + to_utf8(path) + "`.");
    return Input{to_utf8(path.filename()), std::move(*text)};
}

Result<PreparedOutput> prepare_output(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return PreparedOutput{};
    std::optional<std::string> text = read_file(path);
    if (!text) return fail("Cannot read the output file `" + to_utf8(path) + "`.");

    const std::size_t complete = complete_prefix_length(*text);
    const bool partial = complete < text->size();
    if (partial) {
        fs::resize_file(path, complete, ec);
        if (ec) return fail("Cannot repair the output file `" + to_utf8(path) + "`: " + ec.message());
        text->resize(complete);
    }
    return PreparedOutput{std::move(*text), partial};
}

bool FileSink::write_line(const std::string& line) {
    out_ << line << '\n';
    out_.flush();
    return static_cast<bool>(out_);
}

}  // namespace rudo
