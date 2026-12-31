// files.hpp · the inputs and the output on disk. Only std::filesystem.
#pragma once

#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/paths.hpp"
#include "runtime/journal.hpp"
#include "runtime/source.hpp"

namespace rudo {

// The inputs of a folder (its files, without subfolders or hidden ones), sorted by name; or the
// only file, if the path is a file. The id of each input is the name.
class FileSource : public Source {
public:
    static Result<std::unique_ptr<Source>> open(const fs::path& input);

    std::size_t size() const override { return paths_.size(); }
    Result<std::optional<Input>> next() override;

private:
    std::vector<fs::path> paths_;
    std::size_t next_ = 0;
};

// Prepares the output file to append lines and returns what it already had.
// If the last line was left half written (interrupted while writing), it is removed from the
// file: otherwise the new line would be glued to it and both would be ruined.
struct PreparedOutput {
    std::string contents;  // only the complete lines
    bool dropped_partial = false;
};
Result<PreparedOutput> prepare_output(const fs::path& path);

// Appends each line to the end of the file and flushes it at once: a Ctrl+C loses nothing
// of what was already announced as done.
class FileSink : public LineSink {
public:
    explicit FileSink(const fs::path& path) : out_(path, std::ios::binary | std::ios::app) {}

    bool is_open() const { return out_.is_open(); }
    bool write_line(const std::string& line) override;

private:
    std::ofstream out_;
};

}  // namespace rudo
