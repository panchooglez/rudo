// journal.hpp · the output file as a journal: what was already done, so an interrupted run continues.
//
// Each finished step and each finished input is one JSON line, written as soon as it ends. A line
// is only valid if its fingerprint matches: changing the flow, the model or the input redoes the work.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "core/jsonl.hpp"
#include "runtime/step.hpp"

namespace rudo {

// Where lines go. write_line must leave the line stored before returning.
struct LineSink {
    virtual ~LineSink() = default;
    virtual bool write_line(const std::string& line) = 0;
};

// The error of an output file that no longer accepts lines.
std::unexpected<Error> fail_write();

// 64-bit FNV-1a over  a \0 b \0 c,  as 16 hexadecimal digits.
// Not cryptographic: it only has to change when something changes.
std::string fingerprint(std::string_view a, std::string_view b, std::string_view c);

inline constexpr std::string_view kStateAccepted = "accepted";
inline constexpr std::string_view kStateRejected = "rejected";
inline constexpr std::string_view kStateStarted = "started";  // write-ahead of a `once` step

// "accepted" or "rejected".
constexpr std::string_view final_state(bool accepted) { return accepted ? kStateAccepted : kStateRejected; }

// Rounding for written times.
double seconds_rounded(double s);

struct DoneEntry {
    std::string fingerprint;
    bool accepted = false;
};
using DoneMap = std::map<std::string, DoneEntry>;

// A step as it was recorded. Without `raw` and `trace`, which are not stored.
struct StepEntry : StepOutcome {
    std::string fingerprint;
    std::string state;  // accepted | rejected | started

    bool finished() const { return state == kStateAccepted || state == kStateRejected; }
};
using StepDoneMap = std::map<std::string, StepEntry>;  // key: step_key(input, step)

std::string step_key(std::string_view input, std::string_view step);

std::string make_step_record(std::string_view input, std::string_view step, const StepEntry& entry, double seconds);

// What was already done according to an output file.
struct Journal {
    DoneMap done;
    StepDoneMap steps;
};

Journal read_journal(std::string_view contents);

}  // namespace rudo
