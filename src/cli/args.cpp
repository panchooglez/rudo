#include "cli/args.hpp"

#include <algorithm>

namespace rudo::cli {

Result<Args> Args::parse(int argc, char** argv, const Spec& spec) {
    const auto is_one_of = [](const std::vector<std::string_view>& names, std::string_view name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    Args args;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (!arg.starts_with("--")) {
            args.positional_.push_back(arg);
        } else if (is_one_of(spec.flags, arg)) {
            args.options_[arg];
        } else if (!is_one_of(spec.options, arg)) {
            return fail("Unknown option: " + arg);
        } else if (++i < argc) {
            args.options_[arg].push_back(argv[i]);
        } else {
            return fail(arg + " needs a value.");
        }
    }
    if (args.positional_.size() < spec.min_positional) return fail("Missing arguments.");
    if (args.positional_.size() > spec.max_positional) return fail("Too many arguments: `" + args.positional_[spec.max_positional] + "`.");
    return args;
}

std::string Args::value(std::string_view option, std::string fallback) const {
    const auto it = options_.find(option);
    return it == options_.end() || it->second.empty() ? std::move(fallback) : it->second.back();
}

std::vector<std::string> Args::values(std::string_view option) const {
    const auto it = options_.find(option);
    return it == options_.end() ? std::vector<std::string>{} : it->second;
}

}  // namespace rudo::cli
