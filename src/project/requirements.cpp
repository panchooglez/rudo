#include "project/requirements.hpp"

#include <algorithm>

#include "core/text.hpp"
#include "project/programs.hpp"

namespace rudo {
namespace {

void add_once(std::vector<std::string>& names, const std::string& name) {
    if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
}

template <class T>
std::string names_of(const std::map<std::string, T>& items) {
    std::vector<std::string> names;
    for (const auto& [name, value] : items) names.push_back(name);
    return names.empty() ? "none" : join(names);
}

}  // namespace

std::vector<std::string> used_programs(const Program& program) {
    std::vector<std::string> names;
    add_once(names, program.input_program);
    for_each_step(program, [&](const Step& s) { add_once(names, s.exec); });
    return names;
}

std::vector<std::string> used_contexts(const Program& program) {
    std::vector<std::string> names;
    for_each_step(program, [&](const Step& s) { add_once(names, s.context); });
    return names;
}

std::vector<std::string> used_models(const Program& program) {
    std::vector<std::string> names;
    for_each_step(program, [&](const Step& s) {
        add_once(names, s.model);
        if (s.fallback_model) add_once(names, *s.fallback_model);
    });
    return names;
}

std::vector<std::string> undeclared_names(const Program& program, const ProjectConfig& config) {
    const std::string file = to_utf8(config.file);
    std::vector<std::string> problems;
    for (const std::string& name : used_programs(program)) {
        if (config.programs.contains(name)) continue;
        problems.push_back("the flow uses program `" + name + "`, which is not in " + file + " (available: " + names_of(config.programs) + ")");
    }
    for (const std::string& name : used_contexts(program)) {
        if (config.contexts.contains(name)) continue;
        problems.push_back("the flow uses context `" + name + "`, which is not in " + file + " (available: " + names_of(config.contexts) + ")");
    }
    return problems;
}

std::vector<std::string> project_problems(const Program& program, const ProjectConfig& config) {
    std::vector<std::string> problems = undeclared_names(program, config);
    for (const std::string& name : used_programs(program)) {
        const auto it = config.programs.find(name);
        if (it == config.programs.end()) continue;
        if (const auto bad = verify_program(it->second)) problems.push_back(*bad);
    }
    return problems;
}

}  // namespace rudo
