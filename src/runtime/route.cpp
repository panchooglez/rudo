#include "runtime/route.hpp"

#include <algorithm>

#include "lang/expr_eval.hpp"
#include "lang/refs.hpp"

namespace rudo {
namespace {

Result<Next> decide_match(const Program& p, const Route& route, const Json& values) {
    const Json* value = find_ref(values, route.ref);
    std::string key;
    if (const auto* text = as_string(value)) key = *text;
    else if (const auto* flag = as_bool(value)) key = *flag ? "true" : "false";
    else return fail("route `match " + route.ref + "` did not find that field in the response");

    const auto arm = std::find_if(route.arms.begin(), route.arms.end(), [&](const MatchArm& a) { return a.key == key; });
    if (arm != route.arms.end()) return to_next(p, arm->target);
    if (route.otherwise) return to_next(p, *route.otherwise);
    return fail("route `match " + route.ref + "` has no branch for `" + key + "`");
}

Result<Next> decide_when(const Program& p, const Route& route, const Json& values) {
    for (const WhenArm& arm : route.whens) {
        const Result<Value> value = evaluate(*arm.cond, values);
        if (!value) return fail("condition `" + format_expr(*arm.cond) + "` could not be evaluated (" + value.error().msg + ")");
        const bool* holds = std::get_if<bool>(&*value);
        if (!holds) return fail("condition `" + format_expr(*arm.cond) + "` does not give true or false");
        if (*holds) return to_next(p, arm.target);
    }
    return to_next(p, *route.otherwise);
}

}  // namespace

Next to_next(const Program& p, const Target& target) {
    switch (target.kind) {
        case Target::Kind::Step: return {Next::Kind::Step, p.index_of(target.name), {}};
        case Target::Kind::Reject: return {Next::Kind::Reject, -1, target.reason};
        case Target::Kind::End: break;
    }
    return {};
}

Result<Next> decide_route(const Program& p, int i, const Json& values) {
    const Route& route = p.step(i).route;
    switch (route.kind) {
        case Route::Kind::Goto: return to_next(p, route.target);
        case Route::Kind::Match: return decide_match(p, route, values);
        case Route::Kind::When: return decide_when(p, route, values);
        case Route::Kind::Sequence: break;
    }
    if (i + 1 < p.step_count()) return Next{Next::Kind::Step, i + 1, {}};
    return Next{};
}

}  // namespace rudo
