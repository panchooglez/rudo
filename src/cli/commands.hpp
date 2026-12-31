// commands.hpp · one entry point per command. Each one gets argc/argv as they are and returns
// the exit code of the process (exit_codes.hpp).
#pragma once

namespace rudo::cli {

int cmd_new(int argc, char** argv);
int cmd_run(int argc, char** argv);
int cmd_test(int argc, char** argv);
int cmd_explain(int argc, char** argv);
int cmd_compare(int argc, char** argv);
int cmd_doctor(int argc, char** argv);
int cmd_trust(int argc, char** argv);

}  // namespace rudo::cli
