// stats.hpp · statistics of the measurements: Wilson interval and exact sign test.
//
// Pure functions over numbers, with nothing of the domain.
#pragma once

#include <algorithm>
#include <cmath>

namespace rudo {

// --- 95 % Wilson interval ---

struct Interval {
    double low = 0, high = 0;
};

// With 46 of 50: 81.2 % – 96.8 %.
Interval wilson(int successes, int total);

// --- comparing two flows over the same cases ---
//
// With paired cases (the same inputs in both flows) what matters are the DISCORDANT
// cases: those where one is right and the other is not. Concordant ones do not tell which
// is better. With no real difference, each discordant case would be A's or B's with probability 1/2:
// the exact sign test (binomial, no approximations) gives the probability of seeing a split
// this uneven or more by pure luck.

// P(X <= k) for X ~ Binomial(n, 1/2), exact except for double precision rounding.
double binomial_cdf_half(int n, int k);

// two-sided p of the exact sign test with `only_a` and `only_b` discordant cases.
double sign_test_p(int only_a, int only_b);

}  // namespace rudo
