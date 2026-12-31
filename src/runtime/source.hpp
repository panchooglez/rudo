// source.hpp · where the inputs of a flow come from.
//
// An input is a stable identifier (used to resume) and a text. They come from files (platform/files.hpp)
// or stdin, divided according to `input = …` (formats.hpp). Another source (a queue, an API) only has to
// implement `Source` and be registered in cli/session.cpp. The rest of rudo does not notice.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/json.hpp"

namespace rudo {

struct Input {
    std::string id;  // unique within the source (for files, the name)
    std::string text;
    std::string problem = {};  // why it cannot be processed: it is rejected with this reason, without spending a call
};

struct Source {
    virtual ~Source() = default;
    virtual std::size_t size() const = 0;  // how many inputs there will be; 0 = unknown
    // The next input, or empty at the end. They are requested one by one: no need to hold them all in memory.
    virtual Result<std::optional<Input>> next() = 0;
};

// Inputs that are already in memory.
class MemorySource : public Source {
public:
    explicit MemorySource(std::vector<Input> inputs) : inputs_(std::move(inputs)) {}
    std::size_t size() const override { return inputs_.size(); }
    Result<std::optional<Input>> next() override {
        if (next_ >= inputs_.size()) return std::optional<Input>{};
        return std::optional<Input>{inputs_[next_++]};
    }

private:
    std::vector<Input> inputs_;
    std::size_t next_ = 0;
};

}  // namespace rudo
