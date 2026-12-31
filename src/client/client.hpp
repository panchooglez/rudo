// client.hpp · runs a flow from another C++ program, in a few lines:
//
//   #include "client/client.hpp"
//
//   const rudo::client::Answer answer = rudo::client::run("extract", rudo::Json::Object{{"text", text}}, {.folder = "shop"});
//   if (answer.ok()) use(answer.response);
//
// It launches the `rudo` executable and reads its events (docs/embedding.md), so a failure in a flow
// cannot bring your program down, and stopping it stops the model and the programs too. `run` waits for
// the answer: in a program with windows, call it from a std::jthread and pass its stop_token.
#pragma once

#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "core/json.hpp"

namespace rudo::client {

// Where the flow is.
struct Progress {
    std::string step;
    std::string status;         // started, accepted, rejected
    int number = 0, total = 0;  // the step, counting from 1, and how many the flow has
    int item = 0, items = 0;    // the current item of an `over`; 0 if there is none
    double seconds = 0;         // when it ends

    double fraction() const;  // of the whole flow, from 0 to 1, for a progress bar
};

struct Options {
    std::string executable = "rudo";  // a path, or a name to look up in the PATH
    std::string folder;               // where to run: the one of the project. Empty: the current one
    std::vector<std::string> args;    // more options of `rudo run`, such as {"--seed", "7"}
    std::function<void(const Progress&)> on_progress;  // called from another thread
    std::stop_token stop;
};

struct Answer {
    enum class Status {
        Accepted,  // `response` has the fields of the flow
        Rejected,  // no response complied with the flow; `reason` tells why
        Stopped,   // through `Options::stop`
        NoModel,   // Ollama does not respond, or lacks the model
        Failed,    // anything else: rudo is missing, the flow has errors…
    };
    Status status = Status::Failed;
    Json response;
    std::string reason;  // for people; empty if it was accepted

    bool ok() const { return status == Status::Accepted; }
};

// Runs a flow with one input: a text, or an object if the flow declares `input = { … }`.
// `flow` is the name of a flow of the project in `folder`, or the path of a .flow file.
Answer run(const std::string& flow, const Json& input, const Options& options = {});

}  // namespace rudo::client
