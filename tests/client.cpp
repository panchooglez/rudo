// client.cpp · a program that uses rudo::client, for the end-to-end tests:
//   rudo_client <rudo> <folder> <flow> <input as JSON> <stop after ms, or 0>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "client/client.hpp"

namespace {

const char* status_name(rudo::client::Answer::Status status) {
    using Status = rudo::client::Answer::Status;
    switch (status) {
        case Status::Accepted: return "accepted";
        case Status::Rejected: return "rejected";
        case Status::Stopped: return "stopped";
        case Status::NoModel: return "no model";
        case Status::Failed: return "failed";
    }
    return "?";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 6) return 1;
    const auto input = rudo::parse(argv[4]);
    if (!input) return 1;
    std::stop_source stop;
    if (const int ms = std::atoi(argv[5]); ms > 0) {
        std::thread([stop, ms]() mutable {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            stop.request_stop();
        }).detach();
    }
    rudo::Json::Array steps;
    const rudo::client::Answer answer = rudo::client::run(argv[3], *input, {
        .executable = argv[1],
        .folder = argv[2],
        .on_progress = [&](const rudo::client::Progress& p) { steps.push_back(p.status); },
        .stop = stop.get_token(),
    });
    std::printf("%s\n", rudo::dump(rudo::Json::Object{{"status", status_name(answer.status)}, {"response", answer.response}, {"reason", answer.reason}, {"steps", steps}}).c_str());
    return 0;
}
