// error.hpp · how rudo reports failures: a value (`Result<T>`), never an exception across modules.
#pragma once

#include <expected>
#include <string>
#include <utility>

namespace rudo {

struct Error {
    std::string msg;
    int line = 0;  // 1-based; 0 = no position
    int col = 0;   // 1-based, in bytes
    // true = retrying is pointless (Ollama down, unknown model, timeout…):
    // the program stops with exit code 3 (4 if a program failed, 5 if the results could not be written).
    bool fatal = false;
    // Where a fatal error comes from; it decides the exit code.
    enum class Source { Other, Model, Process, Output } source = Source::Other;
};

template <class T>
using Result = std::expected<T, Error>;

// Shortcuts for `return fail("…");` in a function that returns a Result.
inline std::unexpected<Error> fail(std::string msg) { return std::unexpected(Error{.msg = std::move(msg)}); }
inline std::unexpected<Error> fail_at(int line, int col, std::string msg) {
    return std::unexpected(Error{.msg = std::move(msg), .line = line, .col = col});
}
inline std::unexpected<Error> fail_fatal(std::string msg, Error::Source source = Error::Source::Other) {
    return std::unexpected(Error{.msg = std::move(msg), .fatal = true, .source = source});
}

}  // namespace rudo
