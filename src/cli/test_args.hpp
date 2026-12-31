// test_args.hpp · what `rudo test` is asked to do.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cli/options.hpp"

namespace rudo::cli {

struct TestArgs {
    std::string flow, cases;  // empty flow: every flow of the project. Empty cases: those of the project
    std::string out;          // --out; empty: the default place
    std::optional<double> min_accuracy;
    bool record = false, replay = false;
    Options options;

    // The models to compare: several `--model name=…` for the same name. With fewer than two there is
    // nothing to compare and the only value is already in `options.models`.
    std::string compared_name;
    std::vector<std::string> compared_models;

    bool compares() const { return compared_models.size() > 1; }
    bool whole_project() const { return flow.empty(); }
};

Result<TestArgs> parse_test_args(const Args& args);
Args::Spec test_spec();

}  // namespace rudo::cli
