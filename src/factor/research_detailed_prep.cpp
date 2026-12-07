#include "research_detailed_prep.hpp"

namespace fincore::research_detailed_prep_internal {

std::string csv_list(const std::vector<std::string>& values) {
    std::string result;
    for (const auto& value : values) {
        if (!result.empty()) {
            result.push_back(',');
        }
        result += value;
    }
    return result;
}

std::string python_repr(const std::string_view value) {
    std::string result{"'"};
    for (const char character : value) {
        if (character == '\\' || character == '\'') {
            result.push_back('\\');
        }
        if (character == '\n') {
            result += "\\n";
        } else if (character == '\r') {
            result += "\\r";
        } else if (character == '\t') {
            result += "\\t";
        } else {
            result.push_back(character);
        }
    }
    result.push_back('\'');
    return result;
}

double pearson(const std::span<const double> left,
               const std::span<const double> right) {
    if (left.size() != right.size() || left.size() < 2U) {
        return nan;
    }
    double left_mean = 0.0;
    double right_mean = 0.0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        left_mean += left[index];
        right_mean += right[index];
    }
    left_mean /= static_cast<double>(left.size());
    right_mean /= static_cast<double>(right.size());
    double covariance = 0.0;
    double left_variance = 0.0;
    double right_variance = 0.0;
    for (std::size_t index = 0; index < left.size(); ++index) {
        const double x = left[index] - left_mean;
        const double y = right[index] - right_mean;
        covariance += x * y;
        left_variance += x * x;
        right_variance += y * y;
    }
    const double inverse_degrees_of_freedom =
        1.0 / static_cast<double>(left.size() - 1U);
    covariance *= inverse_degrees_of_freedom;
    left_variance *= inverse_degrees_of_freedom;
    right_variance *= inverse_degrees_of_freedom;
    if (!(left_variance > 0.0) || !(right_variance > 0.0)) {
        return nan;
    }
    // Match the pinned pandas/NumPy corrcoef path: np.cov first scales each
    // covariance by 1/(n-1), then corrcoef divides successively by each
    // standard deviation and clips the result. A single sqrt(var_x*var_y)
    // division is algebraically equivalent but can erase one-ulp differences
    // that affect the detailed ICIR summary for near-perfect daily ICs.
    const double left_deviation = std::sqrt(left_variance);
    const double right_deviation = std::sqrt(right_variance);
    double value = covariance / left_deviation;
    value /= right_deviation;
    if (!std::isfinite(value)) {
        return nan;
    }
    return std::clamp(value, -1.0, 1.0);
}


summary_values summarize(const std::vector<double>& values) {
    summary_values result;
    result.mean = 0.0;
    for (const double value : values) {
        if (std::isfinite(value)) {
            result.mean += value;
            ++result.count;
        }
    }
    if (result.count == 0U) {
        result.mean = nan;
        return result;
    }
    result.mean /= static_cast<double>(result.count);
    if (result.count < 2U) {
        return result;
    }
    double squared = 0.0;
    for (const double value : values) {
        if (std::isfinite(value)) {
            const double delta = value - result.mean;
            squared += delta * delta;
        }
    }
    result.deviation = std::sqrt(
        squared / static_cast<double>(result.count - 1U));
    if (result.deviation > 0.0 && std::isfinite(result.deviation)) {
        result.ratio = result.mean / result.deviation;
    }
    return result;
}

void append_diagnostic(research_detailed_result& result,
                       const std::string& factor,
                       const std::string& stage,
                       const std::string& severity,
                       const std::string& code,
                       const std::string& message) {
    result.diagnostics.push_back(
        {factor, stage, severity, code, message});
}

void preprocess_cross_section(const std::size_t begin,
                              const std::size_t end, factor_series& panel,
                              const std::string& method,
                              std::vector<std::size_t>& order,
                              std::vector<std::size_t>& sort_scratch) {
    if (method == "none") {
        return;
    }
    if (method == "cross_section_rank") {
        order.clear();
        for (std::size_t row = begin; row < end; ++row) {
            if (!std::isnan(panel.values[row])) {
                order.push_back(row);
            }
        }
        detail::stable_sort_indices_by_double_value(
            order, sort_scratch,
            [&panel](const std::size_t row) { return panel.values[row]; });
        // Finish sorting before writes; each later tie run remains untouched.
        for (std::size_t first = 0; first < order.size();) {
            std::size_t last = first + 1U;
            while (last < order.size() &&
                   panel.values[order[last]] == panel.values[order[first]]) {
                ++last;
            }
            const double average_rank =
                (static_cast<double>(first + 1U) +
                 static_cast<double>(last)) /
                2.0;
            const double percentile =
                average_rank / static_cast<double>(order.size());
            for (std::size_t rank = first; rank < last; ++rank) {
                panel.values[order[rank]] = percentile;
            }
            first = last;
        }
        return;
    }

    // pandas skips NaN but includes +/-Inf. Any infinite member makes the
    // row-wise mean/std projection undefined; preserve that outcome instead
    // of silently coercing infinity to a missing value before preprocessing.
    for (std::size_t row = begin; row < end; ++row) {
        if (std::isinf(panel.values[row])) {
            for (std::size_t collapsed = begin; collapsed < end;
                 ++collapsed) {
                panel.values[collapsed] = nan;
            }
            return;
        }
    }
    std::size_t finite_count = 0U;
    double total = 0.0;
    for (std::size_t row = begin; row < end; ++row) {
        const double value = panel.values[row];
        if (!std::isnan(value)) {
            ++finite_count;
            total += value;
        }
    }
    if (finite_count < 2U) {
        for (std::size_t row = begin; row < end; ++row) {
            panel.values[row] = nan;
        }
        return;
    }
    const double mean = total / static_cast<double>(finite_count);
    double squared = 0.0;
    for (std::size_t row = begin; row < end; ++row) {
        const double value = panel.values[row];
        if (!std::isnan(value)) {
            const double delta = value - mean;
            squared += delta * delta;
        }
    }
    const double deviation = std::sqrt(
        squared / static_cast<double>(finite_count - 1U));
    if (!(deviation > 0.0) || !std::isfinite(deviation)) {
        for (std::size_t row = begin; row < end; ++row) {
            panel.values[row] = nan;
        }
        return;
    }
    for (std::size_t row = begin; row < end; ++row) {
        const double value = panel.values[row];
        panel.values[row] =
            std::isnan(value) ? nan : (value - mean) / deviation;
    }
}

std::size_t count_finite(const std::vector<double>& values) {
    return static_cast<std::size_t>(std::count_if(
        values.begin(), values.end(),
        [](const double value) { return std::isfinite(value); }));
}

double numpy_percentile_sorted_indices(
    const std::vector<double>& values,
    const std::vector<std::size_t>& sorted_indices,
    const double percentile) {
    if (sorted_indices.empty()) {
        throw factor_data_error{"cannot quantize an empty group"};
    }
    // pandas qcut builds probabilities with np.linspace, multiplies them by
    // 100, then calls Series.quantile -> np.percentile. Preserve those two
    // floating-point conversions and NumPy's interpolation branch: the
    // latter intentionally interpolates from the upper endpoint for gamma
    // >= 0.5 to reduce cancellation.
    const double virtual_index =
        static_cast<double>(sorted_indices.size() - 1U) * percentile;
    const auto lower = static_cast<std::size_t>(std::floor(virtual_index));
    const auto upper = static_cast<std::size_t>(std::ceil(virtual_index));
    if (lower == upper) {
        return values[sorted_indices[lower]];
    }
    const double gamma = virtual_index - static_cast<double>(lower);
    const double left = values[sorted_indices[lower]];
    const double right = values[sorted_indices[upper]];
    if (gamma >= 0.5) {
        return right - (right - left) * (1.0 - gamma);
    }
    return left + (right - left) * gamma;
}

std::vector<double> pandas_qcut_edges_sorted_indices(
    const std::vector<double>& values,
    const std::vector<std::size_t>& sorted_indices,
    const int quantiles) {
    if (sorted_indices.empty()) {
        throw factor_data_error{"cannot quantize an empty group"};
    }

    std::vector<double> edges;
    edges.reserve(static_cast<std::size_t>(quantiles) + 1U);
    const double step = 1.0 / static_cast<double>(quantiles);
    for (int index = 0; index <= quantiles; ++index) {
        const double probability =
            index == quantiles
                ? 1.0
                : static_cast<double>(index) * step;
        const double pandas_percentile = probability * 100.0;
        const double numpy_probability = pandas_percentile / 100.0;
        edges.push_back(numpy_percentile_sorted_indices(
            values, sorted_indices, numpy_probability));
    }
    for (std::size_t index = 1U; index < edges.size(); ++index) {
        if (!(edges[index] > edges[index - 1U])) {
            throw factor_data_error{"Bin edges must be unique"};
        }
    }
    return edges;
}

int pandas_qcut_label(const double value, const std::vector<double>& edges) {
    // qcut uses right-closed intervals and searchsorted(side="left").
    // Values are drawn from the finite sample used to construct the endpoints.
    const auto upper = std::lower_bound(edges.begin() + 1, edges.end(), value);
    if (upper == edges.end()) {
        return static_cast<int>(edges.size()) - 1;
    }
    return static_cast<int>(upper - edges.begin());
}

factor_loss_report make_detailed_loss_report(
    const std::size_t input_count, const std::size_t finite_factor_count,
    const std::size_t forward_returns_count,
    const std::size_t binning_count) {
    if (input_count == 0U) {
        throw factor_data_error{"factor must contain at least one observation"};
    }
    factor_loss_report report;
    report.input_count = input_count;
    report.finite_factor_count = finite_factor_count;
    report.forward_returns_count = forward_returns_count;
    report.binning_count = binning_count;
    const double denominator = static_cast<double>(input_count);
    report.factor_input_loss =
        static_cast<double>(input_count - finite_factor_count) / denominator;
    report.forward_returns_loss =
        static_cast<double>(finite_factor_count - forward_returns_count) /
        denominator;
    report.binning_loss =
        static_cast<double>(forward_returns_count - binning_count) /
        denominator;
    report.total_loss = report.factor_input_loss +
                        report.forward_returns_loss + report.binning_loss;
    return report;
}


detailed_factor_order_cache::detailed_factor_order_cache(
    const factor_series& panel) {
    std::size_t max_date_size = 0U;
    for (std::size_t date_begin = 0U; date_begin < panel.dates.size();) {
        std::size_t date_end = date_begin + 1U;
        while (date_end < panel.dates.size() &&
               panel.dates[date_end] == panel.dates[date_begin]) {
            ++date_end;
        }
        max_date_size = std::max(max_date_size, date_end - date_begin);
        date_begin = date_end;
    }
    row_offset_to_paired_local.resize(max_date_size);
}

detailed_horizon_workspace prepare_detailed_horizon(
    const factor_series& panel, const std::vector<double>& labels,
    const research_spec& spec,
    detailed_factor_order_cache& factor_order_cache,
    std::vector<std::size_t>& sort_scratch) {
    if (labels.size() != panel.dates.size()) {
        throw factor_data_error{
            "detailed forward labels must match panel row count"};
    }

    detailed_horizon_workspace prepared;
    prepared.panel_rows.reserve(panel.dates.size());
    prepared.quantiles.reserve(panel.dates.size());
    prepared.factor_ranks.reserve(panel.dates.size());
    std::set<int> available_quantiles;
    std::vector<std::size_t> valid_rows;
    std::vector<double> date_values;
    std::vector<std::size_t> sorted_local_indices;
    std::size_t finite_factor_count = 0U;
    std::size_t forward_returns_count = 0U;
    std::size_t binning_count = 0U;

    for (std::size_t date_begin = 0U; date_begin < panel.dates.size();) {
        std::size_t date_end = date_begin + 1U;
        while (date_end < panel.dates.size() &&
               panel.dates[date_end] == panel.dates[date_begin]) {
            ++date_end;
        }

        valid_rows.clear();
        date_values.clear();
        sorted_local_indices.clear();
        for (std::size_t row = date_begin; row < date_end; ++row) {
            if (!std::isfinite(panel.values[row])) {
                continue;
            }
            ++finite_factor_count;
            if (!std::isfinite(labels[row])) {
                continue;
            }
            ++forward_returns_count;
            factor_order_cache.row_offset_to_paired_local[row - date_begin] =
                date_values.size();
            valid_rows.push_back(row);
            date_values.push_back(panel.values[row]);
        }

        if (!valid_rows.empty()) {
            auto sorted_rows =
                factor_order_cache.sorted_finite_rows_by_date.find(
                    panel.dates[date_begin]);
            if (sorted_rows ==
                factor_order_cache.sorted_finite_rows_by_date.end()) {
                std::vector<std::size_t> finite_factor_rows;
                finite_factor_rows.reserve(date_end - date_begin);
                for (std::size_t row = date_begin; row < date_end; ++row) {
                    if (std::isfinite(panel.values[row])) {
                        finite_factor_rows.push_back(row);
                    }
                }
                detail::stable_sort_indices_by_double_value(
                    finite_factor_rows, sort_scratch,
                    [&panel](const std::size_t row) {
                        return panel.values[row];
                    });
                sorted_rows =
                    factor_order_cache.sorted_finite_rows_by_date.emplace(
                        panel.dates[date_begin],
                        std::move(finite_factor_rows))
                        .first;
            }
            sorted_local_indices.reserve(date_values.size());
            for (const std::size_t row : sorted_rows->second) {
                if (std::isfinite(labels[row])) {
                    sorted_local_indices.push_back(
                        factor_order_cache.row_offset_to_paired_local[
                            row - date_begin]);
                }
            }

            std::vector<double> edges;
            try {
                edges = pandas_qcut_edges_sorted_indices(
                    date_values, sorted_local_indices, spec.quantiles);
            } catch (const factor_data_error&) {
                if (spec.max_loss == 0.0) {
                    throw;
                }
                // Python's qcut wrapper catches a per-date binning exception
                // when no_raise=True and leaves that cross-section unassigned.
                date_begin = date_end;
                continue;
            }

            const std::size_t run_begin = prepared.panel_rows.size();
            for (const std::size_t row : valid_rows) {
                const int quantile =
                    pandas_qcut_label(panel.values[row], edges);
                prepared.panel_rows.push_back(row);
                prepared.quantiles.push_back(quantile);
                prepared.factor_ranks.push_back(nan);
                available_quantiles.insert(quantile);
                ++binning_count;
            }
            for (std::size_t first = 0U;
                 first < sorted_local_indices.size();) {
                std::size_t last = first + 1U;
                const double tied_value =
                    date_values[sorted_local_indices[first]];
                while (last < sorted_local_indices.size() &&
                       date_values[sorted_local_indices[last]] == tied_value) {
                    ++last;
                }
                const double rank =
                    (static_cast<double>(first + 1U) +
                     static_cast<double>(last)) /
                    2.0;
                for (std::size_t position = first; position < last;
                     ++position) {
                    prepared.factor_ranks[
                        run_begin + sorted_local_indices[position]] = rank;
                }
                first = last;
            }
            prepared.date_runs.push_back(
                {run_begin, prepared.panel_rows.size()});
        }

        date_begin = date_end;
    }

    prepared.loss_report = make_detailed_loss_report(
        panel.dates.size(), finite_factor_count, forward_returns_count,
        binning_count);
    if (prepared.loss_report.total_loss > spec.max_loss) {
        std::ostringstream message;
        message << std::fixed << std::setprecision(1)
                << "max_loss (" << spec.max_loss * 100.0
                << "%) exceeded " << prepared.loss_report.total_loss * 100.0
                << "%, consider increasing it.";
        throw factor_loss_exceeded{message.str(), prepared.loss_report};
    }
    prepared.available_quantiles.assign(available_quantiles.begin(),
                                          available_quantiles.end());
    return prepared;
}

std::vector<double> average_ranks_including_infinities(
    const std::vector<double>& values,
    std::vector<std::size_t>& sort_scratch) {
    std::vector<std::size_t> order;
    order.reserve(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!std::isnan(values[index])) {
            order.push_back(index);
        }
    }
    detail::stable_sort_indices_by_double_value(
        order, sort_scratch,
        [&values](const std::size_t index) { return values[index]; });
    std::vector<double> result(values.size(), nan);
    for (std::size_t first = 0U; first < order.size();) {
        std::size_t last = first + 1U;
        while (last < order.size() &&
               values[order[last]] == values[order[first]]) {
            ++last;
        }
        const double rank =
            (static_cast<double>(first + 1U) + static_cast<double>(last)) /
            2.0;
        for (std::size_t position = first; position < last; ++position) {
            result[order[position]] = rank;
        }
        first = last;
    }
    return result;
}

void average_ranks_including_infinities_into(
    const std::span<const double> values, const std::span<double> result,
    std::vector<std::size_t>& sort_scratch) {
    if (values.size() != result.size()) {
        throw factor_data_error{
            "detailed rank input and output must have equal lengths"};
    }
    std::fill(result.begin(), result.end(), nan);
    std::vector<std::size_t> order;
    order.reserve(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!std::isnan(values[index])) {
            order.push_back(index);
        }
    }
    detail::stable_sort_indices_by_double_value(
        order, sort_scratch,
        [&values](const std::size_t index) { return values[index]; });
    for (std::size_t first = 0U; first < order.size();) {
        std::size_t last = first + 1U;
        while (last < order.size() &&
               values[order[last]] == values[order[first]]) {
            ++last;
        }
        const double rank =
            (static_cast<double>(first + 1U) + static_cast<double>(last)) /
            2.0;
        for (std::size_t position = first; position < last; ++position) {
            result[order[position]] = rank;
        }
        first = last;
    }
}

void average_ranks_in_panel_order_into(
    const std::span<const double> values,
    const std::vector<std::size_t>& sorted_rows,
    const std::span<double> result) {
    if (values.size() != result.size()) {
        throw factor_data_error{
            "detailed rank input and output must have equal lengths"};
    }
    for (std::size_t first = 0U; first < sorted_rows.size();) {
        std::size_t last = first + 1U;
        const double tied_value = values[sorted_rows[first]];
        while (last < sorted_rows.size() &&
               values[sorted_rows[last]] == tied_value) {
            ++last;
        }
        const double rank =
            (static_cast<double>(first + 1U) + static_cast<double>(last)) /
            2.0;
        for (std::size_t position = first; position < last; ++position) {
            result[sorted_rows[position]] = rank;
        }
        first = last;
    }
}

int turnover_lag(const std::string& label) {
    if (label.empty() || label.back() != 'D') {
        return 1;
    }
    try {
        std::size_t consumed = 0U;
        const int value = std::stoi(label.substr(0U, label.size() - 1U),
                                    &consumed);
        return consumed == label.size() - 1U && value > 0 ? value : 1;
    } catch (...) {
        return 1;
    }
}

void add_manifest(research_detailed_result& result,
                  const std::string& factor_name,
                  const research_spec& spec,
                  const int direction,
                  const std::vector<std::string>& periods) {
    std::ostringstream max_loss;
    max_loss << std::setprecision(std::numeric_limits<double>::max_digits10)
             << spec.max_loss;
    result.manifest = {
        {"api_version", research_detailed_api_version},
        {"schema_version", std::to_string(research_detailed_result_schema_version)},
        {"factor", factor_name},
        {"label", spec.label},
        {"preprocess", spec.preprocess},
        {"start_ns", std::to_string(spec.start)},
        {"end_ns", std::to_string(spec.end)},
        {"targets", csv_list(spec.targets)},
        {"periods", csv_list(periods)},
        {"quantiles", std::to_string(spec.quantiles)},
        {"min_assets", std::to_string(spec.min_assets)},
        {"min_quantile_assets", std::to_string(spec.min_quantile_assets)},
        {"max_loss", max_loss.str()},
        {"stability_lags", csv_list(spec.stability_lags)},
        {"direction", std::to_string(direction)},
        {"snapshot_id", spec.snapshot_id},
        {"price_basis", spec.price_basis},
        {"calendar_id", spec.calendar_id},
        {"frequency", spec.frequency},
        {"groups_count", std::to_string(spec.groups.size())},
    };
}

void add_table_counts(research_detailed_result& result,
                      const std::size_t signal_rows,
                      const std::size_t label_rows) {
    result.manifest["rows_signals"] = std::to_string(signal_rows);
    result.manifest["rows_labels"] = std::to_string(label_rows);
    result.manifest["rows_ic"] = std::to_string(result.ic.size());
    result.manifest["rows_ic_summary"] =
        std::to_string(result.ic_summary.size());
    result.manifest["rows_quantile_returns"] =
        std::to_string(result.quantile_returns.size());
    result.manifest["rows_turnover"] =
        std::to_string(result.turnover.size());
    result.manifest["rows_spreads"] = std::to_string(result.spreads.size());
    result.manifest["rows_stability"] =
        std::to_string(result.stability.size());
    result.manifest["rows_correlation"] =
        std::to_string(result.correlation.size());
    result.manifest["rows_comparisons"] =
        std::to_string(result.comparisons.size());
    result.manifest["rows_coverage"] =
        std::to_string(result.coverage.size());
    result.manifest["rows_diagnostics"] =
        std::to_string(result.diagnostics.size());
}


}  // namespace fincore::research_detailed_prep_internal
