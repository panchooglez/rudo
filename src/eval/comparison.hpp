// comparison.hpp · compares two flows measured over the same cases (exact sign test).
#pragma once

#include <string>
#include "eval/measurements.hpp"
#include "eval/stats.hpp"

namespace rudo {

struct Comparison {
    int cases = 0;
    int both = 0, neither = 0, only_a = 0, only_b = 0;  // right = correct
    double p = 1.0;
};

Result<Comparison> compare_measurements(const Measurement& a, const Measurement& b);

}  // namespace rudo
