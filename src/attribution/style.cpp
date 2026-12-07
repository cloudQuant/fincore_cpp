#include "style_internal.hpp"

namespace fincore::attribution_style_internal {

void require_finite(const double value, const char* const message) {
    if (!std::isfinite(value)) {
        throw input_error{message};
    }
}

void require_finite_values(const std::span<const double> values,
                           const char* const message) {
    for (const double value : values) {
        require_finite(value, message);
    }
}


double compounded_return(const std::span<const double> returns,
                         const std::size_t start,
                         const std::size_t count) {
    double wealth{1.0};
    for (std::size_t offset{0U}; offset < count; ++offset) {
        const double multiplier{1.0 + returns[start + offset]};
        require_finite(multiplier, "style analysis momentum multiplier is not finite");
        wealth *= multiplier;
        require_finite(wealth, "style analysis momentum wealth is not finite");
    }
    const double result{wealth - 1.0};
    require_finite(result, "style analysis momentum return is not finite");
    return result;
}


welford_block_state push_welford_obs(const welford_block_state& prev,
                                     const double x) noexcept {
    const std::uint32_t count = prev.count + 1U;
    const double delta = x - prev.mean;
    const double mean = prev.mean + delta / static_cast<double>(count);
    const double m2 = prev.m2 + delta * (x - mean);
    return {count, mean, m2};
}

welford_block_state merge_welford_states(const welford_block_state& a,
                                         const welford_block_state& b) noexcept {
    if (a.count == 0U) {
        return b;
    }
    if (b.count == 0U) {
        return a;
    }
    const std::uint32_t total = a.count + b.count;
    const double n_a = static_cast<double>(a.count);
    const double n_b = static_cast<double>(b.count);
    const double n_tot = static_cast<double>(total);
    const double delta = b.mean - a.mean;
    const double mean = a.mean + delta * (n_b / n_tot);
    const double m2 = a.m2 + b.m2 + delta * delta * (n_a * n_b / n_tot);
    return {total, mean, m2};
}


std::vector<timestamp> ordinal_index(const std::size_t count) {
    std::vector<timestamp> result;
    result.reserve(count);
    for (std::size_t position{0U}; position < count; ++position) {
        if (position > static_cast<std::size_t>(
                           std::numeric_limits<timestamp>::max())) {
            throw input_error{"style analysis ordinal index is not representable"};
        }
        result.push_back(static_cast<timestamp>(position));
    }
    return result;
}


[[nodiscard]] bool is_empty_shaped(const dataframe& frame) {
    const auto shape = frame.shape();
    return shape.first == 0U || shape.second == 0U;
}

std::string copy_external_name(const dataframe::ColNameType& raw_name,
                               const char* const empty_message,
                               const char* const nul_message) {
    const std::string name{raw_name.begin(), raw_name.end()};
    if (name.empty()) {
        throw input_error{empty_message};
    }
    if (name.find('\0') != std::string::npos) {
        throw input_error{nul_message};
    }
    return name;
}


std::string performance_output_name(const std::string& style_name) {
    constexpr std::string_view suffix{"_return"};
    const std::size_t capacity = dataframe::ColNameType::capacity();
    if (capacity == 0U || style_name.size() >= capacity ||
        suffix.size() >= capacity - style_name.size()) {
        throw input_error{
            "style performance output column name is not representable"};
    }
    return style_name + std::string{suffix};
}


}  // namespace fincore::attribution_style_internal

namespace fincore {
using namespace attribution_style_internal;

namespace {

struct validated_inputs {
    std::vector<std::string> asset_names;
    std::vector<std::span<const double>> asset_returns;
};

struct style_weights {
    std::string_view name;
    std::vector<double> weights;
};


void validate_optional_values(const std::span<const double> values,
                              const std::size_t asset_count,
                              const char* const message) {
    if (values.empty()) {
        return;
    }
    if (values.size() != asset_count) {
        throw input_error{message};
    }
    require_finite_values(values, message);
}

void validate_options(const style_analysis_options& options,
                      const std::size_t asset_count) {
    validate_optional_values(options.market_caps, asset_count,
                             "style analysis market caps must match assets and be finite");
    validate_optional_values(options.book_to_price, asset_count,
                             "style analysis book-to-price values must match assets and be finite");
    validate_optional_values(options.value_scores, asset_count,
                             "style analysis value scores must match assets and be finite");
    for (const double quantile : options.size_quantiles) {
        if (!std::isfinite(quantile) || quantile < 0.0 || quantile > 1.0) {
            throw input_error{"style analysis size quantiles must be finite values in [0, 1]"};
        }
    }
}

validated_inputs validate_asset_returns(const dataframe& asset_returns,
                                        const style_analysis_options& options) {
    const auto& index = asset_returns.get_index();
    if (index.empty()) {
        throw input_error{"style analysis requires at least one observation"};
    }

    const auto shape = asset_returns.shape();
    const auto double_columns = asset_returns.get_columns_info<double>();
    if (shape.second == 0U || double_columns.size() != shape.second) {
        throw input_error{"style analysis assets must contain only double columns"};
    }

    std::unordered_set<std::string> seen_names;
    seen_names.reserve(double_columns.size());
    std::vector<std::string> asset_names;
    std::vector<std::span<const double>> values;
    asset_names.reserve(double_columns.size());
    values.reserve(double_columns.size());
    for (const auto& info : double_columns) {
        const auto& raw_name = std::get<0>(info);
        if (raw_name.empty()) {
            throw input_error{"style analysis asset names must not be empty"};
        }
        if (raw_name.find('\0') != std::string::npos) {
            throw input_error{"style analysis asset names must not contain an embedded NUL"};
        }
        const std::string name{raw_name.c_str()};
        if (!seen_names.insert(name).second) {
            throw input_error{"style analysis asset names must be distinct"};
        }

        const auto& column = asset_returns.get_column<double>(name.c_str());
        if (column.size() != index.size()) {
            throw input_error{
                "style analysis asset columns must match the frame index length"};
        }
        require_finite_values(column, "style analysis returns must be finite");
        asset_names.push_back(name);
        values.emplace_back(column.data(), column.size());
    }
    validate_options(options, values.size());
    return {std::move(asset_names), std::move(values)};
}

// Exposures are clamped at zero before the weights are formed, so a negative
// reading contributes nothing rather than subtracting, and a set that is all zero
// or all negative keeps every weight at zero instead of being normalized into a
// uniform tilt.
std::vector<double> normalized_mask(std::vector<double> values) {
    double total{0.0};
    for (double& value : values) {
        require_finite(value, "style analysis exposure is not finite");
        value = std::max(value, 0.0);
        total += value;
        require_finite(total, "style analysis exposure total is not finite");
    }
    if (total > 0.0) {
        for (double& value : values) {
            value /= total;
        }
    }
    return values;
}

std::vector<double> mask_at_least(const std::span<const double> values,
                                  const double threshold) {
    std::vector<double> result;
    result.reserve(values.size());
    for (const double value : values) {
        result.push_back(value >= threshold ? 1.0 : 0.0);
    }
    return result;
}

std::vector<double> mask_below(const std::span<const double> values,
                               const double threshold) {
    std::vector<double> result;
    result.reserve(values.size());
    for (const double value : values) {
        result.push_back(value < threshold ? 1.0 : 0.0);
    }
    return result;
}

std::vector<double> mask_mid(const std::span<const double> values,
                             const double lower,
                             const double upper) {
    std::vector<double> result;
    result.reserve(values.size());
    for (const double value : values) {
        result.push_back(value >= lower && value < upper ? 1.0 : 0.0);
    }
    return result;
}

double checked_median(const std::span<const double> values,
                      const char* const message) {
    const double value = detail::linear_percentile(values, .5);
    require_finite(value, message);
    return value;
}


// Welford's running update rather than a sum of squared deviations: the mean is
// corrected by each delta before the increment uses it, which keeps a long return
// series from losing the spread to cancellation, and the divisor stays n because
// the result feeds a ratio that is read as a population dispersion.
double population_standard_deviation(const std::span<const double> values) {
    double mean{0.0};
    double sum_of_squares{0.0};
    std::size_t count{0U};
    for (const double value : values) {
        ++count;
        const double delta{value - mean};
        require_finite(delta, "style analysis volatility intermediate is not finite");
        mean += delta / static_cast<double>(count);
        require_finite(mean, "style analysis volatility intermediate is not finite");
        const double adjusted_delta{value - mean};
        const double increment{delta * adjusted_delta};
        require_finite(increment, "style analysis volatility intermediate is not finite");
        sum_of_squares += increment;
        require_finite(sum_of_squares,
                       "style analysis volatility intermediate is not finite");
    }
    const double variance{sum_of_squares / static_cast<double>(count)};
    require_finite(variance, "style analysis volatility is not finite");
    const double result{std::sqrt(variance)};
    require_finite(result, "style analysis volatility is not finite");
    return result;
}


std::vector<double> rolling_volatilities(const std::span<const double> returns) {
    std::vector<double> values;
    const std::size_t n = returns.size();
    if (n < minimum_volatility_observations) {
        return values;
    }
    constexpr std::size_t B = maximum_volatility_window;
    std::vector<welford_block_state> prefix(n);
    std::vector<welford_block_state> suffix(n);
    for (std::size_t b0 = 0U; b0 < n; b0 += B) {
        const std::size_t b1 = std::min(n, b0 + B);
        welford_block_state acc{};
        for (std::size_t i = b0; i < b1; ++i) {
            acc = push_welford_obs(acc, returns[i]);
            prefix[i] = acc;
        }
        welford_block_state rev{};
        for (std::size_t i = b1; i > b0; --i) {
            rev = push_welford_obs(rev, returns[i - 1U]);
            suffix[i - 1U] = rev;
        }
    }
    values.reserve(n - minimum_volatility_observations + 1U);
    for (std::size_t end{minimum_volatility_observations}; end <= n; ++end) {
        const std::size_t start{end > B ? end - B : 0U};
        const std::size_t end_inc = end - 1U;
        const welford_block_state st =
            (start / B == end_inc / B)
                ? prefix[end_inc]
                : merge_welford_states(suffix[start], prefix[end_inc]);
        if (!std::isfinite(st.m2) || !(st.m2 >= 0.0)) {
            values.push_back(
                population_standard_deviation(returns.subspan(start, end - start)));
        } else {
            const double variance = st.m2 / static_cast<double>(end - start);
            const double sd = std::sqrt(variance);
            if (!std::isfinite(sd)) {
                values.push_back(population_standard_deviation(
                    returns.subspan(start, end - start)));
            } else {
                values.push_back(sd);
            }
        }
    }
    return values;
}


std::vector<style_weights> calculate_styles(
    const std::vector<std::span<const double>>& asset_returns,
    const style_analysis_options& options) {
    const std::size_t asset_count{asset_returns.size()};
    std::vector<style_weights> styles;
    styles.reserve(options.market_caps.empty() ? 7U : 9U);

    const auto append = [&styles](const std::string_view name,
                                  std::vector<double> weights) {
        styles.push_back({name, normalized_mask(std::move(weights))});
    };

    if (options.market_caps.empty()) {
        append(style_equal_weight_column, std::vector<double>(asset_count, 1.0));
    } else {
        const double upper{detail::linear_percentile(
            options.market_caps, options.size_quantiles[1U])};
        require_finite(upper, "style analysis size percentile is not finite");
        const double selected_lower{detail::linear_percentile(
            options.market_caps, options.size_quantiles[0U])};
        require_finite(selected_lower, "style analysis size percentile is not finite");
        append(style_large_column, mask_at_least(options.market_caps, upper));
        append(style_mid_column, mask_mid(options.market_caps, selected_lower, upper));
        append(style_small_column, mask_below(options.market_caps, selected_lower));
    }

    const std::size_t observation_count{asset_returns.front().size()};
    const std::size_t lookback{std::min(options.momentum_window, observation_count)};
    std::vector<double> momentum_returns;
    momentum_returns.reserve(asset_count);
    for (const std::span<const double> values : asset_returns) {
        momentum_returns.push_back(compounded_return(
            values, observation_count - lookback, lookback));
    }
    const double momentum_threshold{checked_median(
        momentum_returns, "style analysis momentum median is not finite")};
    append(style_winner_column, mask_at_least(momentum_returns, momentum_threshold));
    append(style_loser_column, mask_below(momentum_returns, momentum_threshold));

    if (options.value_scores.empty() && options.book_to_price.empty()) {
        append(style_value_column, std::vector<double>(asset_count, 1.0));
        append(style_growth_column, std::vector<double>(asset_count, 1.0));
    } else {
        const std::span<const double> selected_scores{
            options.value_scores.empty() ? options.book_to_price : options.value_scores};
        const double threshold{checked_median(
            selected_scores, "style analysis value median is not finite")};
        append(style_value_column, mask_at_least(selected_scores, threshold));
        append(style_growth_column, mask_below(selected_scores, threshold));
    }

    std::vector<double> high_mask;
    std::vector<double> low_mask;
    high_mask.reserve(asset_count);
    low_mask.reserve(asset_count);
    for (const std::span<const double> values : asset_returns) {
        const auto volatility = rolling_volatilities(values);
        if (volatility.empty()) {
            high_mask.push_back(0.0);
            low_mask.push_back(0.0);
            continue;
        }
        const double median{checked_median(
            volatility, "style analysis volatility median is not finite")};
        high_mask.push_back(volatility.back() >= median ? 1.0 : 0.0);
        low_mask.push_back(volatility.back() < median ? 1.0 : 0.0);
    }
    append(style_high_column, std::move(high_mask));
    append(style_low_column, std::move(low_mask));
    return styles;
}

double style_return(const std::vector<std::span<const double>>& asset_returns,
                    const std::span<const double> weights) {
    double total_weight{0.0};
    for (const double weight : weights) {
        total_weight += weight;
        require_finite(total_weight, "style analysis weight total is not finite");
    }
    if (total_weight == 0.0) {
        return std::numeric_limits<double>::quiet_NaN();
    }

    double total{0.0};
    const std::size_t observation_count{asset_returns.front().size()};
    for (std::size_t row{0U}; row < observation_count; ++row) {
        double daily_return{0.0};
        for (std::size_t asset{0U}; asset < asset_returns.size(); ++asset) {
            const double contribution{asset_returns[asset][row] * weights[asset]};
            require_finite(contribution, "style analysis style return is not finite");
            daily_return += contribution;
            require_finite(daily_return, "style analysis style return is not finite");
        }
        total += daily_return;
        require_finite(total, "style analysis style return is not finite");
    }
    const double result{total / static_cast<double>(observation_count)};
    require_finite(result, "style analysis style return is not finite");
    return result;
}

std::vector<double> overall_returns(
    const std::vector<std::span<const double>>& asset_returns) {
    const std::size_t asset_count{asset_returns.size()};
    const std::size_t observation_count{asset_returns.front().size()};
    const double weight{1.0 / static_cast<double>(asset_count)};
    require_finite(weight, "style analysis equal weight is not finite");

    std::vector<double> values;
    values.reserve(observation_count);
    for (std::size_t row{0U}; row < observation_count; ++row) {
        double value{0.0};
        for (const std::span<const double> asset : asset_returns) {
            const double contribution{asset[row] * weight};
            require_finite(contribution, "style analysis overall return is not finite");
            value += contribution;
            require_finite(value, "style analysis overall return is not finite");
        }
        values.push_back(value);
    }
    return values;
}

style_analysis_result materialize_result(
    const dataframe& asset_returns,
    std::vector<std::string> asset_names,
    const std::vector<std::span<const double>>& values,
    std::vector<style_weights> styles) {
    std::vector<std::string> style_names;
    std::vector<double> style_returns;
    style_names.reserve(styles.size());
    style_returns.reserve(styles.size());
    for (const style_weights& style : styles) {
        style_names.emplace_back(style.name);
        style_returns.push_back(style_return(values, style.weights));
    }

    dataframe exposures;
    exposures.load_index(ordinal_index(asset_names.size()));
    exposures.load_column<std::string>(style_asset_column.data(), std::move(asset_names),
                                       hmdf::nan_policy::dont_pad_with_nans);
    for (auto& style : styles) {
        exposures.load_column<double>(style.name.data(), std::move(style.weights),
                                      hmdf::nan_policy::dont_pad_with_nans);
    }

    dataframe summary;
    summary.load_index(ordinal_index(style_names.size()));
    summary.load_column<std::string>(style_name_column.data(), std::move(style_names),
                                     hmdf::nan_policy::dont_pad_with_nans);
    summary.load_column<double>(style_return_column.data(), std::move(style_returns),
                                hmdf::nan_policy::dont_pad_with_nans);

    dataframe overall;
    const auto& input_index = asset_returns.get_index();
    overall.load_index(std::vector<timestamp>{input_index.begin(), input_index.end()});
    overall.load_column<double>(style_return_column.data(), overall_returns(values),
                                hmdf::nan_policy::dont_pad_with_nans);
    return {std::move(exposures), std::move(summary), std::move(overall)};
}

style_analysis_result style_analysis_impl(const dataframe& asset_returns,
                                          const style_analysis_options& options) {
    auto inputs = validate_asset_returns(asset_returns, options);
    auto styles = calculate_styles(inputs.asset_returns, options);
    return materialize_result(asset_returns, std::move(inputs.asset_names),
                              inputs.asset_returns, std::move(styles));
}

struct performance_returns {
    std::vector<std::string> asset_names;
    std::vector<std::span<const double>> values;
    std::size_t row_count;
};

struct performance_style {
    std::string output_name;
    std::vector<double> aligned_weights;
};


performance_returns validate_performance_returns(const dataframe& asset_returns) {
    const auto& index = asset_returns.get_index();
    const auto shape = asset_returns.shape();
    const auto double_columns = asset_returns.get_columns_info<double>();
    if (shape.first != index.size() || double_columns.size() != shape.second) {
        throw input_error{
            "style performance returns must contain only double columns"};
    }
    if (index.size() - 1U > static_cast<std::size_t>(
                               std::numeric_limits<timestamp>::max())) {
        throw input_error{"style performance ordinal index is not representable"};
    }
    if (index.size() > std::vector<timestamp>{}.max_size() ||
        double_columns.size() > std::vector<std::string>{}.max_size() ||
        double_columns.size() >
            std::vector<std::span<const double>>{}.max_size()) {
        throw input_error{"style performance returns are not representable"};
    }

    performance_returns result;
    result.row_count = index.size();
    result.asset_names.reserve(double_columns.size());
    result.values.reserve(double_columns.size());
    std::unordered_set<std::string> seen_names;
    seen_names.reserve(double_columns.size());
    for (const auto& info : double_columns) {
        std::string name = copy_external_name(
            std::get<0>(info),
            "style performance return asset names must not be empty",
            "style performance return asset names must not contain an embedded NUL");
        if (!seen_names.insert(name).second) {
            throw input_error{
                "style performance return asset names must be distinct"};
        }
        const auto& values = asset_returns.get_column<double>(name.c_str());
        if (values.size() != index.size()) {
            throw input_error{
                "style performance return columns must match the frame index length"};
        }
        require_finite_values(values,
                              "style performance returns must be finite");
        result.asset_names.push_back(std::move(name));
        result.values.emplace_back(values.data(), values.size());
    }
    return result;
}


std::vector<performance_style> validate_and_align_performance_styles(
    const dataframe& style_exposures,
    const std::vector<std::string>& return_asset_names) {
    const auto& index = style_exposures.get_index();
    const auto shape = style_exposures.shape();
    const auto string_columns = style_exposures.get_columns_info<std::string>();
    const auto double_columns = style_exposures.get_columns_info<double>();
    if (shape.first != index.size() || string_columns.size() != 1U ||
        double_columns.empty() ||
        string_columns.size() + double_columns.size() != shape.second) {
        throw input_error{
            "style performance exposures must contain one asset string column and double style columns"};
    }
    for (std::size_t row{0U}; row < index.size(); ++row) {
        if (row > static_cast<std::size_t>(
                      std::numeric_limits<timestamp>::max()) ||
            index[row] != static_cast<timestamp>(row)) {
            throw input_error{
                "style performance exposure index must be ordinal"};
        }
    }

    const std::string asset_column_name = copy_external_name(
        std::get<0>(string_columns.front()),
        "style performance exposure asset column must not be empty",
        "style performance exposure asset column must not contain an embedded NUL");
    if (asset_column_name != style_asset_column) {
        throw input_error{
            "style performance exposures must contain exactly one asset string column"};
    }
    const auto& asset_identities =
        style_exposures.get_column<std::string>(asset_column_name.c_str());
    if (asset_identities.size() != index.size()) {
        throw input_error{
            "style performance exposure asset identities must match the frame index length"};
    }

    std::unordered_map<std::string, std::size_t> exposure_rows;
    exposure_rows.reserve(asset_identities.size());
    for (std::size_t row{0U}; row < asset_identities.size(); ++row) {
        const std::string& identity = asset_identities[row];
        if (identity.empty()) {
            throw input_error{
                "style performance exposure asset identities must not be empty"};
        }
        if (identity.find('\0') != std::string::npos) {
            throw input_error{
                "style performance exposure asset identities must not contain an embedded NUL"};
        }
        if (!exposure_rows.emplace(identity, row).second) {
            throw input_error{
                "style performance exposure asset identities must be distinct"};
        }
    }

    if (double_columns.size() > std::vector<performance_style>{}.max_size()) {
        throw input_error{"style performance style count is not representable"};
    }
    if (!return_asset_names.empty() &&
        double_columns.size() >
            std::vector<double>{}.max_size() / return_asset_names.size()) {
        throw input_error{"style performance aligned weights are not representable"};
    }

    std::vector<performance_style> styles;
    styles.reserve(double_columns.size());
    std::unordered_set<std::string> output_names;
    output_names.reserve(double_columns.size());
    for (const auto& info : double_columns) {
        const std::string style_name = copy_external_name(
            std::get<0>(info),
            "style performance style names must not be empty",
            "style performance style names must not contain an embedded NUL");
        const std::string output_name = performance_output_name(style_name);
        if (!output_names.insert(output_name).second) {
            throw input_error{
                "style performance output column names must be distinct"};
        }

        const auto& raw_weights =
            style_exposures.get_column<double>(style_name.c_str());
        if (raw_weights.size() != index.size()) {
            throw input_error{
                "style performance style columns must match the frame index length"};
        }
        require_finite_values(raw_weights,
                              "style performance weights must be finite");

        std::vector<double> aligned_weights(return_asset_names.size(), 0.0);
        double total{0.0};
        for (std::size_t asset{0U}; asset < return_asset_names.size(); ++asset) {
            const auto found = exposure_rows.find(return_asset_names[asset]);
            if (found != exposure_rows.end()) {
                aligned_weights[asset] = raw_weights[found->second];
            }
            total += aligned_weights[asset];
            require_finite(total,
                           "style performance aligned weight total is not finite");
        }
        if (total > 0.0) {
            for (double& weight : aligned_weights) {
                weight /= total;
                require_finite(
                    weight,
                    "style performance normalized weight is not finite");
            }
        } else {
            std::fill(aligned_weights.begin(), aligned_weights.end(), 0.0);
        }
        styles.push_back({output_name, std::move(aligned_weights)});
    }
    return styles;
}

void validate_performance_output_shape(const std::size_t row_count,
                                       const std::size_t style_count) {
    if (row_count > std::vector<double>{}.max_size() ||
        style_count > std::vector<std::vector<double>>{}.max_size()) {
        throw input_error{"style performance output is not representable"};
    }
    if (row_count != 0U &&
        style_count > std::vector<double>{}.max_size() / row_count) {
        throw input_error{"style performance output is not representable"};
    }
}

dataframe analyze_performance_by_style_impl(
    const dataframe& asset_returns,
    const dataframe& style_exposures) {
    if (is_empty_shaped(asset_returns) || is_empty_shaped(style_exposures) ||
        style_exposures.get_columns_info<double>().empty()) {
        return {};
    }

    const auto returns = validate_performance_returns(asset_returns);
    auto styles = validate_and_align_performance_styles(
        style_exposures, returns.asset_names);
    validate_performance_output_shape(returns.row_count, styles.size());

    std::vector<std::vector<double>> style_returns(styles.size());
    for (std::size_t style{0U}; style < styles.size(); ++style) {
        auto& output = style_returns[style];
        output.reserve(returns.row_count);
        for (std::size_t row{0U}; row < returns.row_count; ++row) {
            double row_return{0.0};
            for (std::size_t asset{0U}; asset < returns.values.size(); ++asset) {
                const double product =
                    returns.values[asset][row] * styles[style].aligned_weights[asset];
                require_finite(product,
                               "style performance weighted product is not finite");
                row_return += product;
                require_finite(row_return,
                               "style performance row return is not finite");
            }
            output.push_back(row_return);
        }
    }

    dataframe result;
    result.load_index(ordinal_index(returns.row_count));
    for (std::size_t style{0U}; style < styles.size(); ++style) {
        result.load_column<double>(styles[style].output_name.c_str(),
                                   std::move(style_returns[style]),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}


}  // namespace

style_analysis_result style_analysis(const dataframe& asset_returns,
                                     const style_analysis_options& options) {
    try {
        return style_analysis_impl(asset_returns, options);
    } catch (const std::bad_alloc&) {
        throw input_error{"style analysis allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"style analysis allocation is not representable"};
    }
}

dataframe analyze_performance_by_style(const dataframe& asset_returns) {
    try {
        if (is_empty_shaped(asset_returns)) {
            return {};
        }
        const style_analysis_result analysis = style_analysis(asset_returns);
        return analyze_performance_by_style(asset_returns, analysis.exposures);
    } catch (const input_error&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw input_error{"style performance allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{
            "style performance allocation is not representable"};
    } catch (const std::exception&) {
        throw input_error{"style performance input is malformed"};
    }
}

dataframe analyze_performance_by_style(const dataframe& asset_returns,
                                       const dataframe& style_exposures) {
    try {
        return analyze_performance_by_style_impl(asset_returns,
                                                 style_exposures);
    } catch (const input_error&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw input_error{"style performance allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{
            "style performance allocation is not representable"};
    } catch (const std::exception&) {
        throw input_error{"style performance input is malformed"};
    }
}


}  // namespace fincore


namespace fincore {
namespace {

void require_provider_frame(const dataframe& frame,
                            const std::string_view context) {
    if (frame.get_index().empty()) {
        throw fincore_error{validation_error(
            std::string(context) + " must return a non-empty dataframe")};
    }
    const auto columns = frame.get_columns_info<double, int, std::string,
                                                bool>();
    if (columns.empty()) {
        throw fincore_error{validation_error(
            std::string(context) + " must return at least one column")};
    }
}

std::string indexed_style_label(const timestamp value) {
    return std::to_string(value);
}

}  // namespace

StyleResult::StyleResult(dataframe exposures, dataframe returns_by_style,
                         dataframe overall_returns)
    : exposures_(std::move(exposures)),
      returns_by_style_(std::move(returns_by_style)),
      overall_returns_(std::move(overall_returns)) {}

StyleResult::StyleResult(style_analysis_result result)
    : StyleResult(std::move(result.exposures),
                  std::move(result.returns_by_style),
                  std::move(result.overall_returns)) {}

const dataframe& StyleResult::exposures() const noexcept { return exposures_; }

const dataframe& StyleResult::returns_by_style() const noexcept {
    return returns_by_style_;
}

const dataframe& StyleResult::overall_returns() const noexcept {
    return overall_returns_;
}

std::map<std::string, double> StyleResult::style_summary() const {
    std::map<std::string, double> summary;
    const auto& index = returns_by_style_.get_index();
    const auto string_columns = returns_by_style_.get_columns_info<std::string>();
    const auto double_columns = returns_by_style_.get_columns_info<double>();

    const std::string style_column{style_name_column};
    std::string return_column{style_return_column};
    bool has_style_column = false;
    for (const auto& info : string_columns) {
        if (std::string{std::get<0>(info).c_str()} == style_column) {
            has_style_column = true;
        }
    }
    bool has_return_column = false;
    for (const auto& info : double_columns) {
        if (std::string{std::get<0>(info).c_str()} == return_column) {
            has_return_column = true;
        }
    }
    if (!has_return_column) {
        if (double_columns.empty()) {
            throw fincore_error{validation_error(
                "returns_by_style must contain a numeric return column",
                "returns_by_style")};
        }
        return_column = std::string{std::get<0>(double_columns.front()).c_str()};
    }

    const auto& values =
        returns_by_style_.get_column<double>(return_column.c_str());
    if (has_style_column) {
        const auto& labels = returns_by_style_.get_column<std::string>(
            style_column.c_str());
        if (labels.size() != values.size() || labels.size() != index.size()) {
            throw fincore_error{validation_error(
                "returns_by_style style and return columns must align",
                "returns_by_style")};
        }
        for (std::size_t row = 0U; row < labels.size(); ++row) {
            summary[labels[row]] = values[row];
        }
        return summary;
    }

    if (index.size() != values.size()) {
        throw fincore_error{validation_error(
            "returns_by_style index must align with its return column",
            "returns_by_style")};
    }
    for (std::size_t row = 0U; row < index.size(); ++row) {
        summary[indexed_style_label(index[row])] = values[row];
    }
    return summary;
}

std::map<std::string, dataframe> StyleResult::to_dict() const {
    std::map<std::string, dataframe> result;
    result.emplace("exposures", exposures_);
    result.emplace("returns_by_style", returns_by_style_);
    result.emplace("overall_returns", overall_returns_);
    return result;
}

dataframe fetch_style_factors(
    const std::vector<std::string>& tickers,
    const std::optional<std::vector<std::string>>& factors,
    const std::string_view library,
    const style_factor_provider& provider) {
    if (tickers.empty()) {
        throw fincore_error{validation_error(
            "Style factor tickers must not be empty", "tickers")};
    }
    for (const std::string& ticker : tickers) {
        if (ticker.empty()) {
            throw fincore_error{validation_error(
                "Style factor tickers must not contain an empty ticker",
                "tickers")};
        }
    }
    if (library.empty()) {
        throw fincore_error{
            validation_error("Style factor library must not be empty", "library")};
    }
    if (!provider) {
        throw fincore_error{
            validation_error("Style factor provider must be callable", "provider")};
    }
    dataframe frame = provider(tickers, factors, library);
    require_provider_frame(frame, "Style factor provider");
    return frame;
}

dataframe fetch_style_factors(
    const std::vector<std::string>& tickers,
    const std::optional<std::vector<std::string>>& factors,
    const style_factor_provider& provider, const std::string_view library) {
    return fetch_style_factors(tickers, factors, library, provider);
}

}  // namespace fincore
