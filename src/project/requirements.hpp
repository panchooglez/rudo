// requirements.hpp · what a flow (and the flows it calls) asks of rudo.json and of the engine.
#pragma once

#include <string>
#include <vector>

#include "project/config.hpp"

namespace rudo {

// Names without repetition, in order of appearance.
std::vector<std::string> used_programs(const Program& program);
std::vector<std::string> used_contexts(const Program& program);
std::vector<std::string> used_models(const Program& program);

// The names of the flow that rudo.json does not declare, each with its explanation.
std::vector<std::string> undeclared_names(const Program& program, const ProjectConfig& config);

// `undeclared_names`, and also the declared programs that cannot run now.
std::vector<std::string> project_problems(const Program& program, const ProjectConfig& config);

}  // namespace rudo
