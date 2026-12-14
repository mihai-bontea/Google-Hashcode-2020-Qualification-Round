#pragma once
#include <cmath>
#include <vector>
#include <algorithm>

#include "Data.h"

struct UrgencyParams
{
    double signup_exponent = 1.0;  // how hard long signups are penalized
    double delay_weight    = 0.5;  // boost for libraries that lose value when started late
    double delay_fraction  = 0.25; // delta, as a fraction of total_days
};

// urgency[i] = V_i(0) / T_i^signup_exponent * (1 + delay_weight * loss_i)
//   T_i = signup_time, M_i = books_per_day, D = total_days
//   V_i(s)  = sum of the top-K adjusted scores, K = min(|B_i|, (D - s - T_i) * M_i)
//   loss_i  = 1 - V_i(delay_fraction) / V_i(0)   (fraction of value lost if signup starts delay_fraction days later)
[[nodiscard]]
inline std::vector<double> compute_library_urgency(const Data& data, const UrgencyParams& params = {})
{
    std::vector<double> urgency(data.nr_libraries, 0.0);
    const int delay_days = std::max(1, int(params.delay_fraction * data.total_days));

    std::vector<double> prefix;
    for (int lib_id = 0; lib_id < data.nr_libraries; ++lib_id)
    {
        const Library& lib = data.library_info[lib_id];
        const auto& books = lib.books_by_adjusted_score;

        prefix.assign(books.size() + 1, 0.0);
        for (std::size_t i = 0; i < books.size(); ++i)
            prefix[i + 1] = prefix[i] + data.rarity_adjusted_score[books[i]];

        auto value_if_started_at = [&](int start_day) -> double {
            const long long scan_days = static_cast<long long>(data.total_days) - start_day - lib.signup_cost;
            if (scan_days <= 0)
                return 0.0;
            const long long capacity = scan_days * lib.books_per_day;
            const auto k = static_cast<std::size_t>(std::min<long long>(capacity, static_cast<long long>(books.size())));
            return prefix[k];
        };

        const double value_now = value_if_started_at(0);
        if (value_now <= 0.0)
            continue; // can't finish signup in time, or only unobtainable/zero books

        const double value_delayed = value_if_started_at(delay_days);
        const double delay_loss = 1.0 - value_delayed / value_now; // in [0, 1]

        const double density = value_now / std::pow(std::max(1, lib.signup_cost), params.signup_exponent);
        urgency[lib_id] = density * (1.0 + params.delay_weight * delay_loss);
    }
    return urgency;
}