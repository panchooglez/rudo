// formats.hpp · how a file becomes inputs (`input = …` in the .flow).
//
// A new format is one more `Splitter` function and a line in `splitter_for`. Whatever is not here
// can be solved without touching rudo: `input = exec "program"` gets the file as is through stdin and
// answers {"inputs": ["text", {"id": "x", "text": "…"}]}.
#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "project/config.hpp"
#include "runtime/process.hpp"
#include "runtime/source.hpp"

namespace rudo {

// Divides one file. A part that cannot be read becomes an input with a `problem`, so the others go on; if
// none can, the file is not what the flow expects and it is an error.
using Splitter = std::function<Result<std::vector<Input>>(const Input&)>;

// The splitter of a built-in format; empty for `text` (the whole file is the input).
Splitter splitter_for(std::string_view format);

// `input = { … }`: a JSON object, or one per line. The `id` of an object names the input, unless the flow declares that field.
Splitter object_splitter(const std::vector<OutputField>& fields);

// `input = exec "program"`. `program` and `runner` must outlive the splitter.
Splitter program_splitter(const AllowedProgram& program, ProcessRunner& runner);

// The files of another source as text: without a byte order mark and, if one is not UTF-8, with that `problem`.
class TextSource : public Source {
public:
    explicit TextSource(std::unique_ptr<Source> files) : files_(std::move(files)) {}

    std::size_t size() const override { return files_->size(); }
    Result<std::optional<Input>> next() override;

private:
    std::unique_ptr<Source> files_;
};

// The inputs of another source, divided with a Splitter.
class SplitSource : public Source {
public:
    SplitSource(std::unique_ptr<Source> files, Splitter split) : files_(std::move(files)), split_(std::move(split)) {}

    std::size_t size() const override { return 0; }  // unknown without reading everything
    Result<std::optional<Input>> next() override;

private:
    std::unique_ptr<Source> files_;
    Splitter split_;
    std::deque<Input> pending_;
    std::set<std::string> seen_;
};

}  // namespace rudo
