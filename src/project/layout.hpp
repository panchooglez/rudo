// layout.hpp · how a project is organized on disk.
//
//   invoices/
//     rudo.json
//     flows/extract.flow       a flow: `rudo run extract inputs/` from any folder of the project
//     tests/extract.jsonl      its cases: `rudo test`
//     tests/recordings/        recorded responses, to test without a model
//     programs/  contexts/     what rudo.json declares
//     results/                 where runs and measurements are written
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/paths.hpp"

namespace rudo {

// A flow and the files that go with it. The others are empty if the flow was given by its path.
struct FlowPaths {
    std::string name;  // "extract", or "billing/extract" for a subfolder
    fs::path flow;
    fs::path cases;      // may not exist
    fs::path recording;  // may not exist
    fs::path inputs;     // may not exist
    fs::path results;    // the folder for what its runs write

    bool by_name() const { return !results.empty(); }
};

class ProjectLayout {
public:
    explicit ProjectLayout(fs::path root) : root_(std::move(root)) {}

    const fs::path& root() const { return root_; }
    fs::path flows() const { return root_ / "flows"; }
    fs::path results() const { return root_ / "results"; }

    FlowPaths flow(const std::string& name) const;
    std::vector<FlowPaths> all_flows() const;  // sorted by name

private:
    fs::path root_;
};

// Where the recorded responses of a cases file go: `recordings/<name>.jsonl`, next to it.
fs::path recording_for(const fs::path& cases);

}  // namespace rudo
