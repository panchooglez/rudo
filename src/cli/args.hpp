// args.hpp · reads the arguments of a command: options (`--name`, `--name value`) and the rest.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"

namespace rudo::cli {

class Args {
public:
    // Which options exist: `flags` have no value and `options` take the next argument.
    struct Spec {
        std::vector<std::string_view> flags = {}, options = {};
        std::size_t min_positional = 0, max_positional = 0;
    };

    // Reads argv[2], argv[3]… An unknown option, a missing value or too many arguments is an Error.
    static Result<Args> parse(int argc, char** argv, const Spec& spec);

    const std::vector<std::string>& positional() const { return positional_; }
    // The argument at that position, or empty if there are fewer.
    std::string at(std::size_t position) const { return position < positional_.size() ? positional_[position] : std::string(); }

    bool has(std::string_view option) const { return options_.contains(option); }
    // The last value given to an option, or `fallback`.
    std::string value(std::string_view option, std::string fallback = {}) const;
    std::vector<std::string> values(std::string_view option) const;

private:
    std::vector<std::string> positional_;
    std::map<std::string, std::vector<std::string>, std::less<>> options_;
};

}  // namespace rudo::cli
