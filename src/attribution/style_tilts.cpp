#include "style_internal.hpp"

namespace fincore {
using namespace attribution_style_internal;

namespace {

struct tilt_inputs {
    std::vector<std::string> asset_names;
    std::vector<std::span<const double>> values;
};

constexpr std::array<std::string_view, 8U> tilt_suffixes{
    "_large", "_small", "_winner", "_loser",
    "_value", "_growth", "_high_vol", "_low_vol"};

tilt_inputs validate_tilt_inputs(const dataframe& asset_returns) {
    const auto& index = asset_returns.get_index();
    const auto shape = asset_returns.shape();
    const auto double_columns = asset_returns.get_columns_info<double>();
    if (shape.first != index.size() || double_columns.size() != shape.second) {
        throw input_error{"style tilts require only double return columns"};
    }
    if (index.size() > std::vector<timestamp>{}.max_size() ||
        double_columns.size() > std::vector<std::string>{}.max_size() ||
        double_columns.size() >
            std::vector<std::span<const double>>{}.max_size()) {
        throw input_error{"style tilts input is not representable"};
    }

    tilt_inputs result;
    result.asset_names.reserve(double_columns.size());
    result.values.reserve(double_columns.size());
    std::unordered_set<std::string> seen_names;
    seen_names.reserve(double_columns.size());
    for (const auto& info : double_columns) {
        std::string name = copy_external_name(
            std::get<0>(info),
            "style tilt asset names must not be empty",
            "style tilt asset names must not contain an embedded NUL");
        if (!seen_names.insert(name).second) {
            throw input_error{"style tilt asset names must be distinct"};
        }
        const auto& values = asset_returns.get_column<double>(name.c_str());
        if (values.size() != index.size()) {
            throw input_error{
                "style tilt return columns must match the frame index length"};
        }
        require_finite_values(values, "style tilt returns must be finite");
        result.asset_names.push_back(std::move(name));
        result.values.emplace_back(values.data(), values.size());
    }
    return result;
}

std::string tilt_output_name(const std::string& asset_name,
                             const std::string_view suffix) {
    const std::size_t capacity = dataframe::ColNameType::capacity();
    if (capacity == 0U || asset_name.size() >= capacity ||
        suffix.size() >= capacity - asset_name.size()) {
        throw input_error{"style tilt output column name is not representable"};
    }
    return asset_name + std::string{suffix};
}

std::vector<std::string> tilt_output_names(
    const std::vector<std::string>& asset_names) {
    if (asset_names.size() > std::numeric_limits<std::size_t>::max() /
                                 tilt_suffixes.size()) {
        throw input_error{"style tilt column count is not representable"};
    }
    const std::size_t column_count{asset_names.size() * tilt_suffixes.size()};
    if (column_count > std::vector<std::string>{}.max_size()) {
        throw input_error{"style tilt column count is not representable"};
    }

    std::vector<std::string> names;
    names.reserve(column_count);
    std::unordered_set<std::string> seen_names;
    seen_names.reserve(column_count);
    for (std::size_t phase{0U}; phase < tilt_suffixes.size(); phase += 2U) {
        for (const std::string& asset_name : asset_names) {
            for (std::size_t member{0U}; member < 2U; ++member) {
                std::string name =
                    tilt_output_name(asset_name, tilt_suffixes[phase + member]);
                if (!seen_names.insert(name).second) {
                    throw input_error{
                        "style tilt output column names must be distinct"};
                }
                names.push_back(std::move(name));
            }
        }
    }
    return names;
}

void validate_tilt_output_shape(const std::size_t row_count,
                                const std::size_t column_count) {
    if (row_count > std::vector<double>{}.max_size() ||
        column_count > std::vector<std::vector<double>>{}.max_size()) {
        throw input_error{"style tilt output is not representable"};
    }
    if (row_count != 0U &&
        column_count > std::vector<double>{}.max_size() / row_count) {
        throw input_error{"style tilt output is not representable"};
    }
}

void average_ranks_into(const std::span<const double> values,
                        std::vector<std::size_t>& order,
                        std::vector<double>& ranks) {
    const std::size_t n = values.size();
    order.resize(n);
    std::iota(order.begin(), order.end(), 0U);
    std::sort(order.begin(), order.end(),
              [&values](const std::size_t left, const std::size_t right) {
                  const double lv = values[left];
                  const double rv = values[right];
                  return (lv < rv) || (lv == rv && left < right);
              });

    ranks.resize(n);
    std::size_t begin{0U};
    while (begin < n) {
        std::size_t end{begin + 1U};
        while (end < n && values[order[end]] == values[order[begin]]) {
            ++end;
        }
        const double rank{
            (static_cast<double>(begin + 1U) + static_cast<double>(end)) / 2.0};
        require_finite(rank, "style tilt rank is not finite");
        for (std::size_t position{begin}; position < end; ++position) {
            ranks[order[position]] = rank;
        }
        begin = end;
    }
}

double median_from_scratch(const std::span<const double> values,
                           std::vector<double>& scratch,
                           const char* const message) {
    scratch.assign(values.begin(), values.end());
    const std::size_t n = scratch.size();
    const std::size_t mid = n / 2U;
    std::nth_element(scratch.begin(),
                     scratch.begin() + static_cast<std::ptrdiff_t>(mid),
                     scratch.end());
    double med = scratch[mid];
    if (n % 2U == 0U) {
        const double lo = *std::max_element(
            scratch.begin(),
            scratch.begin() + static_cast<std::ptrdiff_t>(mid));
        med = 0.5 * (lo + med);
    }
    require_finite(med, message);
    return med;
}

double sample_standard_deviation(const std::span<const double> values,
                                 const std::size_t start,
                                 const std::size_t count) {
    if (count < 2U) {
        throw input_error{
            "style tilt volatility requires at least two observations"};
    }
    double mean{0.0};
    double sum_of_squares{0.0};
    for (std::size_t offset{0U}; offset < count; ++offset) {
        const double value{values[start + offset]};
        const double delta{value - mean};
        require_finite(delta,
                       "style tilt volatility intermediate is not finite");
        mean += delta / static_cast<double>(offset + 1U);
        require_finite(mean,
                       "style tilt volatility intermediate is not finite");
        const double adjusted_delta{value - mean};
        const double increment{delta * adjusted_delta};
        require_finite(increment,
                       "style tilt volatility intermediate is not finite");
        sum_of_squares += increment;
        require_finite(sum_of_squares,
                       "style tilt volatility intermediate is not finite");
    }
    const double variance{sum_of_squares / static_cast<double>(count - 1U)};
    require_finite(variance, "style tilt volatility is not finite");
    const double result{std::sqrt(variance)};
    require_finite(result, "style tilt volatility is not finite");
    return result;
}

std::size_t tilt_column_index(const std::size_t phase,
                              const std::size_t asset,
                              const std::size_t member,
                              const std::size_t asset_count) {
    return phase * asset_count * 2U + asset * 2U + member;
}

dataframe calculate_style_tilts_impl(const dataframe& asset_returns,
                                     const std::size_t window) {
    const auto shape = asset_returns.shape();
    const auto& index = asset_returns.get_index();
    if (shape.first == 0U || shape.second == 0U || index.empty()) {
        return {};
    }

    const std::size_t row_count{index.size()};
    if (row_count < 3U) {
        return {};
    }
    const std::size_t effective_window{std::min(window, row_count - 1U)};
    if (effective_window < 2U) {
        return {};
    }

    const tilt_inputs inputs = validate_tilt_inputs(asset_returns);
    const std::size_t asset_count{inputs.asset_names.size()};
    auto output_names = tilt_output_names(inputs.asset_names);
    const std::size_t output_rows{row_count - effective_window};
    validate_tilt_output_shape(output_rows, output_names.size());

    std::vector<std::vector<double>> output_columns(
        output_names.size(), std::vector<double>(output_rows));
    std::vector<double> latest(asset_count);
    std::vector<double> cumulative(asset_count);
    std::vector<double> volatilities(asset_count);
    const double asset_count_as_double{static_cast<double>(asset_count)};
    require_finite(asset_count_as_double,
                   "style tilt asset count is not representable");

    // Precompute O(T * N) block-anchored two-way product (momentum) and Welford
    // (volatility) scans across all assets, storing transposed [output_row * N + asset]
    // for contiguous cross-sectional reads.
    std::vector<double> pre_mom(output_rows * asset_count);
    std::vector<double> pre_vol(output_rows * asset_count);
    const std::size_t B_mom = std::max<std::size_t>(window, 1U);
    constexpr std::size_t B_vol = maximum_volatility_window;
    std::vector<double> prod_pref(row_count);
    std::vector<double> prod_suff(row_count);
    std::vector<welford_block_state> vol_pref(row_count);
    std::vector<welford_block_state> vol_suff(row_count);

    for (std::size_t asset{0U}; asset < asset_count; ++asset) {
        const auto vals = inputs.values[asset];
        for (std::size_t b0 = 0U; b0 < row_count; b0 += B_mom) {
            const std::size_t b1 = std::min(row_count, b0 + B_mom);
            double p = 1.0;
            for (std::size_t i = b0; i < b1; ++i) {
                const double mult = 1.0 + vals[i];
                require_finite(mult,
                               "style analysis momentum multiplier is not finite");
                p *= mult;
                prod_pref[i] = p;
            }
            double q = 1.0;
            for (std::size_t i = b1; i > b0; --i) {
                q *= (1.0 + vals[i - 1U]);
                prod_suff[i - 1U] = q;
            }
        }
        for (std::size_t b0 = 0U; b0 < row_count; b0 += B_vol) {
            const std::size_t b1 = std::min(row_count, b0 + B_vol);
            welford_block_state acc{};
            for (std::size_t i = b0; i < b1; ++i) {
                acc = push_welford_obs(acc, vals[i]);
                vol_pref[i] = acc;
            }
            welford_block_state rev{};
            for (std::size_t i = b1; i > b0; --i) {
                rev = push_welford_obs(rev, vals[i - 1U]);
                vol_suff[i - 1U] = rev;
            }
        }

        for (std::size_t output_row{0U}; output_row < output_rows; ++output_row) {
            const std::size_t input_row{effective_window + output_row};
            const std::size_t end_inc{input_row - 1U};

            const std::size_t mom_cnt{std::min(window, input_row)};
            const std::size_t mom_start{input_row - mom_cnt};
            const double wealth =
                (mom_start / B_mom == end_inc / B_mom)
                    ? prod_pref[end_inc]
                    : (prod_suff[mom_start] * prod_pref[end_inc]);
            if (!std::isfinite(wealth) || !std::isfinite(wealth - 1.0)) {
                pre_mom[output_row * asset_count + asset] =
                    compounded_return(vals, mom_start, mom_cnt);
            } else {
                pre_mom[output_row * asset_count + asset] = wealth - 1.0;
            }

            const std::size_t vol_cnt{
                std::min(maximum_volatility_window, input_row)};
            const std::size_t vol_start{input_row - vol_cnt};
            if (vol_cnt < 2U) {
                pre_vol[output_row * asset_count + asset] =
                    sample_standard_deviation(vals, vol_start, vol_cnt);
            } else {
                const welford_block_state st =
                    (vol_start / B_vol == end_inc / B_vol)
                        ? vol_pref[end_inc]
                        : merge_welford_states(vol_suff[vol_start],
                                               vol_pref[end_inc]);
                if (!std::isfinite(st.m2) || !(st.m2 >= 0.0)) {
                    pre_vol[output_row * asset_count + asset] =
                        sample_standard_deviation(vals, vol_start, vol_cnt);
                } else {
                    const double sd = std::sqrt(
                        st.m2 / static_cast<double>(vol_cnt - 1U));
                    if (!std::isfinite(sd)) {
                        pre_vol[output_row * asset_count + asset] =
                            sample_standard_deviation(vals, vol_start, vol_cnt);
                    } else {
                        pre_vol[output_row * asset_count + asset] = sd;
                    }
                }
            }
        }
    }

    std::vector<std::size_t> rank_order;
    std::vector<double> size_ranks;
    std::vector<double> value_ranks;
    std::vector<double> vol_scratch;
    const double one_third{asset_count_as_double / 3.0};
    const double two_thirds{2.0 * asset_count_as_double / 3.0};
    const double one_half{asset_count_as_double / 2.0};

    for (std::size_t output_row{0U}; output_row < output_rows; ++output_row) {
        const std::size_t input_row{effective_window + output_row};
        const double* mom_row = pre_mom.data() + output_row * asset_count;
        const double* vol_row = pre_vol.data() + output_row * asset_count;
        for (std::size_t asset{0U}; asset < asset_count; ++asset) {
            latest[asset] = inputs.values[asset][input_row - 1U];
            cumulative[asset] = mom_row[asset];
            volatilities[asset] = vol_row[asset];
        }

        average_ranks_into(latest, rank_order, size_ranks);
        average_ranks_into(cumulative, rank_order, value_ranks);
        const double volatility_median{median_from_scratch(
            volatilities, vol_scratch,
            "style tilt volatility median is not finite")};

        for (std::size_t asset{0U}; asset < asset_count; ++asset) {
            output_columns[tilt_column_index(0U, asset, 0U, asset_count)]
                          [output_row] = size_ranks[asset] <= one_third ? 1.0 : 0.0;
            output_columns[tilt_column_index(0U, asset, 1U, asset_count)]
                          [output_row] = size_ranks[asset] > two_thirds ? 1.0 : 0.0;
            output_columns[tilt_column_index(1U, asset, 0U, asset_count)]
                          [output_row] = cumulative[asset] > 0.0 ? 1.0 : 0.0;
            output_columns[tilt_column_index(1U, asset, 1U, asset_count)]
                          [output_row] = cumulative[asset] <= 0.0 ? 1.0 : 0.0;
            output_columns[tilt_column_index(2U, asset, 0U, asset_count)]
                          [output_row] = value_ranks[asset] <= one_half ? 1.0 : 0.0;
            output_columns[tilt_column_index(2U, asset, 1U, asset_count)]
                          [output_row] = value_ranks[asset] > one_half ? 1.0 : 0.0;
            output_columns[tilt_column_index(3U, asset, 0U, asset_count)]
                          [output_row] =
                volatilities[asset] >= volatility_median ? 1.0 : 0.0;
            output_columns[tilt_column_index(3U, asset, 1U, asset_count)]
                          [output_row] =
                volatilities[asset] < volatility_median ? 1.0 : 0.0;
        }
    }

    if (output_rows > std::vector<timestamp>{}.max_size()) {
        throw input_error{"style tilt output index is not representable"};
    }
    dataframe result;
    result.load_index(std::vector<timestamp>{
        index.begin() + static_cast<std::ptrdiff_t>(effective_window),
        index.end()});
    for (std::size_t column{0U}; column < output_names.size(); ++column) {
        result.load_column<double>(output_names[column].c_str(),
                                   std::move(output_columns[column]),
                                   hmdf::nan_policy::dont_pad_with_nans);
    }
    return result;
}

constexpr double minimum_attribution_standard_deviation{1.0e-15};
constexpr std::uint64_t maximum_exact_double_integer{
    std::uint64_t{1U} << std::numeric_limits<double>::digits};

struct attribution_portfolio {
    std::vector<timestamp> index;
    std::vector<double> values;
};

struct attribution_style {
    std::string name;
    std::span<const double> values;
};

struct paired_moments {
    std::size_t count{0U};
    double left_mean{0.0};
    double right_mean{0.0};
    double left_sum_of_squares{0.0};
    double right_sum_of_squares{0.0};
    double co_moment{0.0};
};

double checked_attribution_count(const std::size_t count,
                                 const char* const message) {
    if constexpr (std::numeric_limits<std::size_t>::digits >
                  std::numeric_limits<double>::digits) {
        if (count > static_cast<std::size_t>(maximum_exact_double_integer)) {
            throw input_error{message};
        }
    }
    const double result{static_cast<double>(count)};
    require_finite(result, message);
    return result;
}

void require_unique_attribution_index(
    const std::vector<timestamp>& index,
    const char* const message) {
    if (index.size() > std::unordered_set<timestamp>{}.max_size()) {
        throw input_error{"style attribution index is not representable"};
    }
    std::unordered_set<timestamp> seen;
    seen.reserve(index.size());
    for (const timestamp value : index) {
        if (!seen.insert(value).second) {
            throw input_error{message};
        }
    }
}

double checked_attribution_mean(const std::span<const double> values,
                                const char* const message) {
    if (values.empty()) {
        throw input_error{message};
    }
    double mean{0.0};
    std::size_t count{0U};
    for (const double value : values) {
        ++count;
        const double delta{value - mean};
        require_finite(delta, message);
        mean += delta / checked_attribution_count(count, message);
        require_finite(mean, message);
    }
    return mean;
}

std::vector<std::string> validate_attribution_selectors(
    const std::span<const std::string_view> selectors) {
    if (selectors.size() > std::vector<std::string>{}.max_size() ||
        selectors.size() > std::unordered_set<std::string>{}.max_size()) {
        throw input_error{"style attribution selector count is not representable"};
    }
    const std::size_t capacity{dataframe::ColNameType::capacity()};
    std::vector<std::string> result;
    std::unordered_set<std::string> seen;
    result.reserve(selectors.size());
    seen.reserve(selectors.size());
    for (const std::string_view selector : selectors) {
        if (selector.empty()) {
            throw input_error{"style attribution selectors must not be empty"};
        }
        if (selector.find('\0') != std::string_view::npos) {
            throw input_error{
                "style attribution selectors must not contain an embedded NUL"};
        }
        if (capacity == 0U || selector.size() >= capacity) {
            throw input_error{
                "style attribution selector is not representable"};
        }
        if (selector == style_attribution_residual_name) {
            throw input_error{
                "style attribution selectors must not contain residual"};
        }
        std::string owned{selector};
        if (!seen.insert(owned).second) {
            throw input_error{"style attribution selectors must be distinct"};
        }
        result.push_back(std::move(owned));
    }
    return result;
}

attribution_portfolio validate_attribution_portfolio(
    const dataframe& portfolio_returns) {
    const auto& raw_index = portfolio_returns.get_index();
    const auto shape = portfolio_returns.shape();
    const auto columns = portfolio_returns.get_columns_info<double>();
    if (shape.first != raw_index.size() || columns.empty() ||
        columns.size() != shape.second) {
        throw input_error{
            "style attribution portfolio must contain only double columns"};
    }
    if (raw_index.size() > std::vector<timestamp>{}.max_size() ||
        raw_index.size() > std::vector<double>{}.max_size() ||
        columns.size() > std::vector<std::span<const double>>{}.max_size()) {
        throw input_error{"style attribution portfolio is not representable"};
    }
    require_unique_attribution_index(
        raw_index, "style attribution portfolio timestamps must be unique");

    std::unordered_set<std::string> seen_names;
    seen_names.reserve(columns.size());
    std::vector<std::span<const double>> values;
    values.reserve(columns.size());
    for (const auto& info : columns) {
        std::string name = copy_external_name(
            std::get<0>(info),
            "style attribution portfolio column names must not be empty",
            "style attribution portfolio column names must not contain an embedded NUL");
        if (!seen_names.insert(name).second) {
            throw input_error{
                "style attribution portfolio column names must be distinct"};
        }
        const auto& column = portfolio_returns.get_column<double>(name.c_str());
        if (column.size() != raw_index.size()) {
            throw input_error{
                "style attribution portfolio columns must match the index length"};
        }
        require_finite_values(
            column, "style attribution portfolio returns must be finite");
        values.emplace_back(column.data(), column.size());
    }

    const double column_count{checked_attribution_count(
        values.size(),
        "style attribution portfolio column count is not representable")};
    std::vector<double> row_means(raw_index.size(), 0.0);
    for (std::size_t row{0U}; row < raw_index.size(); ++row) {
        double total{0.0};
        for (const std::span<const double> column : values) {
            total += column[row];
            require_finite(
                total, "style attribution portfolio row sum is not finite");
        }
        row_means[row] = total / column_count;
        require_finite(
            row_means[row], "style attribution portfolio row mean is not finite");
    }
    return {{raw_index.begin(), raw_index.end()}, std::move(row_means)};
}

std::vector<attribution_style> validate_attribution_styles(
    const dataframe& style_returns,
    const std::vector<std::string>& selectors) {
    const auto& index = style_returns.get_index();
    if (style_returns.shape().first != index.size()) {
        throw input_error{"style attribution style-return index is malformed"};
    }
    require_unique_attribution_index(
        index, "style attribution style-return timestamps must be unique");

    const auto double_columns = style_returns.get_columns_info<double>();
    std::unordered_set<std::string> selected{selectors.begin(), selectors.end()};
    std::unordered_set<std::string> selected_double_names;
    selected_double_names.reserve(selectors.size());
    for (const auto& info : double_columns) {
        const auto& raw_name = std::get<0>(info);
        const std::string name{raw_name.begin(), raw_name.end()};
        if (selected.contains(name)) {
            selected_double_names.insert(name);
        }
    }
    for (const std::string& selector : selectors) {
        if (style_returns.has_column(selector.c_str()) &&
            !selected_double_names.contains(selector)) {
            throw input_error{
                "selected style-return column must be a double column"};
        }
    }

    if (double_columns.size() > std::vector<attribution_style>{}.max_size()) {
        throw input_error{"style attribution style count is not representable"};
    }
    std::vector<attribution_style> styles;
    styles.reserve(std::min(double_columns.size(), selectors.size()));
    for (const auto& info : double_columns) {
        const auto& raw_name = std::get<0>(info);
        const std::string name{raw_name.begin(), raw_name.end()};
        if (!selected.contains(name)) {
            continue;
        }
        const auto& values = style_returns.get_column<double>(name.c_str());
        if (values.size() != index.size()) {
            throw input_error{
                "selected style-return columns must match the index length"};
        }
        require_finite_values(
            values, "selected style returns must be finite");
        styles.push_back({name, {values.data(), values.size()}});
    }
    return styles;
}

void append_paired_moment(paired_moments& moments,
                          const double left,
                          const double right) {
    ++moments.count;
    const double count{checked_attribution_count(
        moments.count, "style attribution pair count is not representable")};

    const double left_delta{left - moments.left_mean};
    const double right_delta{right - moments.right_mean};
    require_finite(left_delta,
                   "style attribution centered portfolio value is not finite");
    require_finite(right_delta,
                   "style attribution centered style value is not finite");
    moments.left_mean += left_delta / count;
    moments.right_mean += right_delta / count;
    require_finite(moments.left_mean,
                   "style attribution portfolio mean is not finite");
    require_finite(moments.right_mean,
                   "style attribution style mean is not finite");

    const double left_adjusted{left - moments.left_mean};
    const double right_adjusted{right - moments.right_mean};
    const double left_increment{left_delta * left_adjusted};
    const double right_increment{right_delta * right_adjusted};
    const double co_increment{left_delta * right_adjusted};
    require_finite(left_increment,
                   "style attribution portfolio variance is not finite");
    require_finite(right_increment,
                   "style attribution style variance is not finite");
    require_finite(co_increment,
                   "style attribution covariance is not finite");
    moments.left_sum_of_squares += left_increment;
    moments.right_sum_of_squares += right_increment;
    moments.co_moment += co_increment;
    require_finite(moments.left_sum_of_squares,
                   "style attribution portfolio variance is not finite");
    require_finite(moments.right_sum_of_squares,
                   "style attribution style variance is not finite");
    require_finite(moments.co_moment,
                   "style attribution covariance is not finite");
}

double contribution_from_moments(const paired_moments& moments) {
    if (moments.count < 3U) {
        return 0.0;
    }
    const double count{checked_attribution_count(
        moments.count, "style attribution pair count is not representable")};
    const double left_variance{moments.left_sum_of_squares / count};
    const double right_variance{moments.right_sum_of_squares / count};
    if (!(left_variance >= 0.0) || !(right_variance >= 0.0)) {
        throw input_error{"style attribution variance is negative"};
    }
    require_finite(left_variance,
                   "style attribution portfolio variance is not finite");
    require_finite(right_variance,
                   "style attribution style variance is not finite");
    const double left_standard_deviation{std::sqrt(left_variance)};
    const double right_standard_deviation{std::sqrt(right_variance)};
    require_finite(left_standard_deviation,
                   "style attribution portfolio deviation is not finite");
    require_finite(right_standard_deviation,
                   "style attribution style deviation is not finite");
    if (left_standard_deviation < minimum_attribution_standard_deviation ||
        right_standard_deviation < minimum_attribution_standard_deviation) {
        return 0.0;
    }
    const double covariance{moments.co_moment / count};
    const double denominator{
        left_standard_deviation * right_standard_deviation};
    require_finite(covariance,
                   "style attribution covariance is not finite");
    require_finite(denominator,
                   "style attribution correlation denominator is not finite");
    if (denominator == 0.0) {
        return 0.0;
    }
    const double correlation{covariance / denominator};
    require_finite(correlation,
                   "style attribution correlation is not finite");
    const double contribution{correlation * moments.right_mean};
    require_finite(contribution,
                   "style attribution contribution is not finite");
    return contribution;
}

double aligned_attribution_contribution(
    const attribution_portfolio& portfolio,
    const std::vector<timestamp>& style_index,
    const std::span<const double> style_values) {
    if (style_index.size() != style_values.size()) {
        throw input_error{"selected style-return column is malformed"};
    }
    std::unordered_map<timestamp, std::size_t> style_positions;
    style_positions.reserve(style_index.size());
    for (std::size_t position{0U}; position < style_index.size(); ++position) {
        style_positions.emplace(style_index[position], position);
    }
    paired_moments moments;
    for (std::size_t position{0U}; position < portfolio.index.size(); ++position) {
        const auto found = style_positions.find(portfolio.index[position]);
        if (found != style_positions.end()) {
            append_paired_moment(moments, portfolio.values[position],
                                 style_values[found->second]);
        }
    }
    return contribution_from_moments(moments);
}

double positional_attribution_contribution(
    const std::span<const double> portfolio,
    const std::span<const double> style) {
    if (portfolio.size() != style.size()) {
        throw input_error{
            "automatic style attribution columns must have equal lengths"};
    }
    paired_moments moments;
    for (std::size_t position{0U}; position < portfolio.size(); ++position) {
        append_paired_moment(moments, portfolio[position], style[position]);
    }
    return contribution_from_moments(moments);
}

dataframe materialize_attribution_result(
    std::vector<std::string> names,
    std::vector<double> contributions,
    const double portfolio_mean) {
    if (names.size() != contributions.size() ||
        names.size() >= std::vector<std::string>{}.max_size() ||
        names.size() >= std::vector<double>{}.max_size() ||
        names.size() > static_cast<std::size_t>(
                           std::numeric_limits<timestamp>::max())) {
        throw input_error{"style attribution result is not representable"};
    }
    double attributed{0.0};
    for (const double contribution : contributions) {
        attributed += contribution;
        require_finite(attributed,
                       "style attribution total is not finite");
    }
    const double residual{portfolio_mean - attributed};
    require_finite(residual, "style attribution residual is not finite");
    names.emplace_back(style_attribution_residual_name);
    contributions.push_back(residual);
    const std::size_t row_count{names.size()};
    if (row_count > std::vector<timestamp>{}.max_size() ||
        row_count > std::vector<std::string>{}.max_size() ||
        row_count > std::vector<double>{}.max_size()) {
        throw input_error{"style attribution result is not representable"};
    }

    dataframe result;
    result.load_index(ordinal_index(row_count));
    result.load_column<std::string>(style_name_column.data(), std::move(names),
                                    hmdf::nan_policy::dont_pad_with_nans);
    result.load_column<double>(style_attribution_contribution_column.data(),
                               std::move(contributions),
                               hmdf::nan_policy::dont_pad_with_nans);
    return result;
}

dataframe calculate_explicit_attribution_impl(
    const dataframe& portfolio_returns,
    const dataframe& style_returns,
    const std::span<const std::string_view> selected_styles) {
    if (is_empty_shaped(portfolio_returns)) {
        return {};
    }
    const auto selectors = validate_attribution_selectors(selected_styles);
    const attribution_portfolio portfolio =
        validate_attribution_portfolio(portfolio_returns);
    const auto styles = validate_attribution_styles(style_returns, selectors);

    if (styles.size() >= std::vector<std::string>{}.max_size() ||
        styles.size() >= std::vector<double>{}.max_size()) {
        throw input_error{"style attribution result is not representable"};
    }

    std::vector<std::string> names;
    std::vector<double> contributions;
    names.reserve(styles.size() + 1U);
    contributions.reserve(styles.size() + 1U);
    const auto& style_index = style_returns.get_index();
    for (const attribution_style& style : styles) {
        names.push_back(style.name);
        contributions.push_back(aligned_attribution_contribution(
            portfolio, style_index, style.values));
    }
    const double portfolio_mean{checked_attribution_mean(
        portfolio.values, "style attribution portfolio mean is not finite")};
    return materialize_attribution_result(
        std::move(names), std::move(contributions), portfolio_mean);
}

dataframe calculate_automatic_attribution_impl(
    const dataframe& asset_returns) {
    if (is_empty_shaped(asset_returns)) {
        return {};
    }
    const style_analysis_result analysis = style_analysis(asset_returns);
    const dataframe performance = analyze_performance_by_style(
        asset_returns, analysis.exposures);
    const auto portfolio = require_double_column(
        analysis.overall_returns, style_return_column);
    require_finite_values(
        portfolio, "style attribution portfolio returns must be finite");

    const auto style_columns = analysis.exposures.get_columns_info<double>();
    if (style_columns.size() >= std::vector<std::string>{}.max_size() ||
        style_columns.size() >= std::vector<double>{}.max_size()) {
        throw input_error{"style attribution result is not representable"};
    }
    std::vector<std::string> names;
    std::vector<double> contributions;
    names.reserve(style_columns.size() + 1U);
    contributions.reserve(style_columns.size() + 1U);
    for (const auto& info : style_columns) {
        const std::string name = copy_external_name(
            std::get<0>(info),
            "automatic style attribution style name must not be empty",
            "automatic style attribution style name must not contain an embedded NUL");
        const std::string performance_name = performance_output_name(name);
        const auto style_values = require_double_column(
            performance, performance_name);
        require_finite_values(
            style_values, "automatic style returns must be finite");
        names.push_back(name);
        contributions.push_back(positional_attribution_contribution(
            portfolio, style_values));
    }
    const double portfolio_mean{checked_attribution_mean(
        portfolio, "style attribution portfolio mean is not finite")};
    return materialize_attribution_result(
        std::move(names), std::move(contributions), portfolio_mean);
}


}  // namespace

dataframe calculate_style_tilts(const dataframe& asset_returns,
                                const std::size_t window) {
    try {
        return calculate_style_tilts_impl(asset_returns, window);
    } catch (const input_error&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw input_error{"style tilt allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"style tilt allocation is not representable"};
    } catch (const std::exception&) {
        throw input_error{"style tilt input is malformed"};
    }
}

dataframe calculate_regression_attribution(
    const dataframe& asset_returns) {
    try {
        return calculate_automatic_attribution_impl(asset_returns);
    } catch (const input_error&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw input_error{"style attribution allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"style attribution allocation is not representable"};
    } catch (const std::exception&) {
        throw input_error{"style attribution input is malformed"};
    }
}

dataframe calculate_regression_attribution(
    const dataframe& portfolio_returns,
    const dataframe& style_returns,
    const std::span<const std::string_view> selected_styles) {
    try {
        return calculate_explicit_attribution_impl(
            portfolio_returns, style_returns, selected_styles);
    } catch (const input_error&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw input_error{"style attribution allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"style attribution allocation is not representable"};
    } catch (const std::exception&) {
        throw input_error{"style attribution input is malformed"};
    }
}

}  // namespace fincore
