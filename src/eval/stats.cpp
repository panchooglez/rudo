#include "eval/stats.hpp"

namespace rudo {

Interval wilson(int successes, int total) {
    if (total <= 0) return {0, 0};
    constexpr double z = 1.959964;
    const double n = total, p = static_cast<double>(successes) / n;
    const double denom = 1 + z * z / n;
    const double center = (p + z * z / (2 * n)) / denom;
    const double half = z * std::sqrt(p * (1 - p) / n + z * z / (4 * n * n)) / denom;
    return {std::max(0.0, center - half), std::min(1.0, center + half)};
}

double binomial_cdf_half(int n, int k) {
    if (k < 0) return 0.0;
    if (k >= n) return 1.0;
    double sum = 0;
    for (int i = 0; i <= k; ++i) {
        sum += std::exp(std::lgamma(n + 1.0) - std::lgamma(i + 1.0) - std::lgamma(n - i + 1.0) - n * std::log(2.0));
    }
    return std::min(1.0, sum);
}

double sign_test_p(int only_a, int only_b) {
    const int n = only_a + only_b;
    if (n == 0) return 1.0;
    return std::min(1.0, 2.0 * binomial_cdf_half(n, std::min(only_a, only_b)));
}

}  // namespace rudo
