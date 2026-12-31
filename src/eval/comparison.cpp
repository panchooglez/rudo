#include "eval/comparison.hpp"

namespace rudo {

Result<Comparison> compare_measurements(const Measurement& a, const Measurement& b) {
    if (a.outcome_by_id.size() != b.outcome_by_id.size() || a.outcome_by_id.empty()) {
        return fail("the two measurements do not have the same number of cases (" + std::to_string(a.outcome_by_id.size()) + " and " +
                    std::to_string(b.outcome_by_id.size()) + "): they are not comparable");
    }
    const std::string correct = outcome_name(Outcome::Correct);
    Comparison c;
    for (const auto& [id, result_a] : a.outcome_by_id) {
        const auto it = b.outcome_by_id.find(id);
        if (it == b.outcome_by_id.end()) return fail("case `" + id + "` is in one measurement and not in the other: they are not comparable");
        const bool right_a = result_a == correct, right_b = it->second == correct;
        ++c.cases;
        ++(right_a ? (right_b ? c.both : c.only_a) : (right_b ? c.only_b : c.neither));
    }
    c.p = sign_test_p(c.only_a, c.only_b);
    return c;
}

}  // namespace rudo
