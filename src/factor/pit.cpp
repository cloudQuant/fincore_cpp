#include <fincore/factor/pit.hpp>

#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace fincore {
namespace {

void validate_point(const pit_point& point) {
    if (!std::isfinite(point.value)) {
        throw factor_data_error{"PIT value must be a finite real number"};
    }
    if (point.known_at < point.as_of) {
        throw factor_data_error{
            "known_at must not precede as_of"};
    }
    if (point.effective_from < point.known_at) {
        throw factor_data_error{
            "effective_from must not precede known_at"};
    }
}

struct indexed_observation {
    const std::string* asset;
    timestamp effective_from;
    timestamp known_at;
    timestamp as_of;
    double value;
    bool in_universe;
};

struct asset_span {
    const std::string* name;
    std::size_t begin;
    std::size_t end;
    std::size_t cursor;
};

}  // namespace

void validate_pit_alignment(const std::vector<pit_point>& points) {
    for (const auto& point : points) {
        validate_point(point);
    }
}

factor_series materialize_pit_factor(
    const std::vector<pit_observation>& observations,
    const std::vector<timestamp>& evaluation_dates) {
    for (std::size_t index = 1U; index < evaluation_dates.size(); ++index) {
        if (!(evaluation_dates[index] > evaluation_dates[index - 1U])) {
            throw factor_data_error{
                "evaluation_dates must be sorted and duplicate-free"};
        }
    }

    std::vector<indexed_observation> ordered;
    ordered.reserve(observations.size());
    for (const auto& observation : observations) {
        if (observation.asset.empty()) {
            throw factor_data_error{
                "observation assets must be non-empty"};
        }
        validate_point(observation.point);
        ordered.push_back({&observation.asset,
                           observation.point.effective_from,
                           observation.point.known_at,
                           observation.point.as_of,
                           observation.point.value,
                           observation.in_universe});
    }

    factor_series factor;
    if (ordered.empty()) {
        return factor;
    }

    std::sort(ordered.begin(), ordered.end(),
              [](const indexed_observation& left,
                 const indexed_observation& right) {
                  if (*left.asset != *right.asset) {
                      return *left.asset < *right.asset;
                  }
                  return std::tie(left.effective_from, left.known_at,
                                  left.as_of) <
                         std::tie(right.effective_from, right.known_at,
                                  right.as_of);
              });

    for (std::size_t idx = 1U; idx < ordered.size(); ++idx) {
        const auto& prev = ordered[idx - 1U];
        const auto& curr = ordered[idx];
        if (*prev.asset == *curr.asset &&
            prev.effective_from == curr.effective_from &&
            prev.known_at == curr.known_at && prev.as_of == curr.as_of) {
            throw factor_data_error{
                "PIT observations must not contain duplicate revisions"};
        }
    }

    if (evaluation_dates.empty()) {
        return factor;
    }

    std::vector<asset_span> spans;
    std::size_t start = 0U;
    while (start < ordered.size()) {
        std::size_t stop = start + 1U;
        while (stop < ordered.size() &&
               *ordered[stop].asset == *ordered[start].asset) {
            ++stop;
        }
        spans.push_back({ordered[start].asset, start, stop, start});
        start = stop;
    }

    const std::size_t max_cells = spans.size() * evaluation_dates.size();
    factor.dates.reserve(max_cells);
    factor.assets.reserve(max_cells);
    factor.values.reserve(max_cells);

    const indexed_observation* obs_ptr = ordered.data();
    for (const timestamp date : evaluation_dates) {
        for (auto& span : spans) {
            std::size_t cur = span.cursor;
            const std::size_t stop = span.end;
            while (cur < stop && obs_ptr[cur].effective_from <= date) {
                ++cur;
            }
            span.cursor = cur;
            if (cur > span.begin) {
                const auto& latest = obs_ptr[cur - 1U];
                if (latest.in_universe) {
                    factor.dates.push_back(date);
                    factor.assets.push_back(*span.name);
                    factor.values.push_back(latest.value);
                }
            }
        }
    }
    return factor;
}

prepared_factor_data prepare_pit_factor_data(
    const std::vector<pit_observation>& observations,
    const dataframe& prices, const std::vector<timestamp>& evaluation_dates,
    const prepare_factor_config& config) {
    if (config.filter_zscore.has_value()) {
        throw factor_data_error{
            "PIT factor preparation does not allow full-sample filter_zscore"};
    }
    const auto factor = materialize_pit_factor(observations, evaluation_dates);
    if (factor.dates.empty()) {
        throw factor_data_error{
            "PIT observations produced no eligible factor values for "
            "evaluation_dates"};
    }
    return prepare_factor_data(factor, prices, config);
}

}  // namespace fincore
