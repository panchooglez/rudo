# Contributing

For a change in the language, open an issue first: what goes into `.flow` is very hard to take out.

## Build and test

CMake 3.21+ and GCC 13+. On Windows, GCC from [MSYS2](https://www.msys2.org) (UCRT64). macOS is not supported yet.

```sh
cmake -S . -B build
cmake --build build -j
ctest --test-dir build -j4 --output-on-failure
cmake --install build --prefix ~/.local
```

With memory checking, on Linux: `cmake -S . -B build-asan -DRUDO_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug`.

The tests need no model: `e2e` runs the executable against a fake Ollama, and the others use the doubles of `tests/doubles.hpp`. `test_ollama_real` uses the real one, and is run by hand.

## Rules

- Every change of behaviour has a test and, if someone will notice it, a line in `CHANGELOG.md`.
- Every flow ends, and its maximum cost is known before running it.
- An error in `doctor` is better than a surprise in the middle of `run`.
- What a model answers is data: never an order, nor free text in an argument.
- What is not known is said, not guessed.
- No dependencies: the standard library and, in `src/platform`, the API of the system.
- Errors are returned as `Result<T>`, with a message a person can act on. No exception crosses a module.
- Exit codes and `--json` events are an interface: add, do not change.
- Each header starts by saying what it is for. Comments explain why, not what.
- No `thread_local` with a destructor: MinGW frees it twice.

## Architecture

| Folder | What it has |
|---|---|
| `src/core` | errors, JSON, texts, paths, SHA-256 |
| `src/lang` | the language: lexer, parser, validation, expressions, templates |
| `src/project` | `rudo.json`, folders, programs, contexts |
| `src/runtime` | running steps and routes, input formats, resuming, traces |
| `src/eval` | cases, measurements and statistics |
| `src/platform` | network, processes, files and console of each system; Ollama |
| `src/client` | running flows from another C++ program |
| `src/cli` | one file per command |

A folder never includes one further down the table. Everything but `cli` is the library `rudo_core`.

An input goes through these places:

1. `lang/parser` reads the flow and those it calls. `lang/validate` checks names, types, routes and cost. A `Program` that exists is correct.
2. `cli/session` prepares what it needs of `rudo.json`, before spending a single call.
3. `runtime/batch` takes the inputs one by one and skips those already done.
4. `runtime/run` follows the steps. `runtime/step` runs those of a model and `runtime/exec` those of a program: ask, judge, retry.
5. `runtime/journal` stores each step as it finishes.

| To add | Touch |
|---|---|
| an input format | `runtime/formats.cpp` |
| an engine | implement `runtime/engine.hpp` and register it in `cli/session.cpp` |
| a source of inputs | implement `runtime/source.hpp` |
| a command | a `cli/cmd_*.cpp` and a line in `cli/usage.cpp` |
| a client | launch `rudo run … --json`, and add it to `libraries` in `tests/e2e.py` |

## Releases

The version is in `CMakeLists.txt`. A push to `main` with a new one builds and publishes it, as `farlier.toml` says. `.github/farlier` is a copy of the tool that does it: do not edit it here.

`sh tools/package.sh` tests rudo and leaves the packages for Windows and Linux in `dist/`, **deleting the earlier ones**. It runs on Linux or WSL.
