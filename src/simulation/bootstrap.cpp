#include <fincore/simulation/bootstrap.hpp>

#include <fincore/error.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr double annualization_scale = 15.874507866387544;
constexpr double fast_moment_safe_bound = 1.0e140;

std::string checked_column_name(const std::string_view column) {
    if (column.empty()) {
        throw input_error{"bootstrap column name must not be empty"};
    }
    if (column.find('\0') != std::string_view::npos) {
        throw input_error{"bootstrap column name must not contain an embedded NUL"};
    }
    return std::string{column};
}

void validate_statistic(const bootstrap_statistic statistic) {
    switch (statistic) {
    case bootstrap_statistic::mean:
    case bootstrap_statistic::sample_standard_deviation:
    case bootstrap_statistic::median:
    case bootstrap_statistic::sharpe_ratio:
    case bootstrap_statistic::sortino_ratio:
    case bootstrap_statistic::minimum:
    case bootstrap_statistic::maximum:
        return;
    }
    throw input_error{"unknown bootstrap statistic"};
}

struct cleaned_population {
    std::vector<double> values;
    double max_abs{0.0};
};

cleaned_population retained_population(const std::span<const double> values) {
    cleaned_population result;
    result.values.reserve(values.size());
    for (const double value : values) {
        if (std::isnan(value)) {
            continue;
        }
        if (!std::isfinite(value)) {
            throw input_error{"bootstrap returns must be finite or NaN"};
        }
        result.values.push_back(value);
        result.max_abs = std::fmax(result.max_abs, std::fabs(value));
    }
    if (result.values.empty()) {
        throw input_error{"bootstrap requires at least one non-NaN return"};
    }
    return result;
}

void validate_output_shape(const std::size_t resample_count) {
    if (resample_count >
        static_cast<std::size_t>(std::numeric_limits<timestamp>::max())) {
        throw input_error{"bootstrap output index is not representable"};
    }
    if (resample_count > std::vector<timestamp>{}.max_size() ||
        resample_count > std::vector<double>{}.max_size()) {
        throw input_error{"bootstrap output allocation is not representable"};
    }
}

void validate_confidence_alpha(const double alpha) {
    if (!std::isfinite(alpha) || alpha <= 0.0 || alpha >= 1.0) {
        throw input_error{"bootstrap confidence alpha must be finite and in (0, 1)"};
    }
}

enum class bootstrap_distribution_consumer {
    confidence_interval,
    summary,
};

std::vector<double> finite_bootstrap_values(
    const dataframe& distribution,
    const bootstrap_distribution_consumer consumer =
        bootstrap_distribution_consumer::confidence_interval) {
    const auto values = require_double_column(distribution, bootstrap_statistic_column);
    if (values.empty()) {
        if (consumer == bootstrap_distribution_consumer::summary) {
            throw input_error{"bootstrap summary requires at least two generated statistics"};
        }
        throw input_error{"bootstrap confidence interval requires at least one resample"};
    }

    std::vector<double> copied{values.begin(), values.end()};
    for (const double value : copied) {
        if (!std::isfinite(value)) {
            if (consumer == bootstrap_distribution_consumer::summary) {
                throw input_error{"bootstrap summary requires finite generated statistics"};
            }
            throw input_error{"bootstrap confidence interval requires finite statistics"};
        }
    }
    return copied;
}

double checked_linear_percentile(const std::vector<double>& ordered, const double percentile) {
    if (ordered.empty() || !std::isfinite(percentile) || percentile < 0.0 ||
        percentile > 1.0) {
        throw input_error{"bootstrap confidence percentile is invalid"};
    }

    const double last_position = static_cast<double>(ordered.size() - 1U);
    const double position = percentile * last_position;
    if (!std::isfinite(last_position) || !std::isfinite(position) || position < 0.0 ||
        position > last_position) {
        throw input_error{"bootstrap confidence percentile position overflowed"};
    }

    const double lower_position = std::floor(position);
    if (!std::isfinite(lower_position) || lower_position < 0.0 ||
        lower_position > static_cast<double>(std::numeric_limits<std::size_t>::max())) {
        throw input_error{"bootstrap confidence percentile index overflowed"};
    }
    const auto lower = static_cast<std::size_t>(lower_position);
    if (lower >= ordered.size()) {
        throw input_error{"bootstrap confidence percentile index is invalid"};
    }
    if (lower == ordered.size() - 1U) {
        return ordered[lower];
    }

    const double weight = position - lower_position;
    const double lower_component = ordered[lower] * (1.0 - weight);
    const double upper_component = ordered[lower + 1U] * weight;
    const double interpolated = lower_component + upper_component;
    if (!std::isfinite(weight) || !std::isfinite(lower_component) ||
        !std::isfinite(upper_component) || !std::isfinite(interpolated)) {
        throw input_error{"bootstrap confidence percentile interpolation overflowed"};
    }
    return interpolated;
}

std::pair<double, double> checked_two_sided_percentiles(std::vector<double>& values,
                                                        const double alpha) {
    if (values.empty()) {
        throw input_error{"bootstrap confidence percentile is invalid"};
    }
    const double lo_pct = alpha / 2.0;
    const double hi_pct = 1.0 - alpha / 2.0;
    if (!std::isfinite(lo_pct) || !std::isfinite(hi_pct) || lo_pct < 0.0 ||
        hi_pct > 1.0) {
        throw input_error{"bootstrap confidence percentile is invalid"};
    }

    const std::size_t n = values.size();
    if (n == 1U) {
        return {values[0], values[0]};
    }

    const double last_pos = static_cast<double>(n - 1U);
    const double pos_lo = lo_pct * last_pos;
    const double pos_hi = hi_pct * last_pos;
    const auto idx_lo = static_cast<std::size_t>(std::floor(pos_lo));
    const auto idx_hi = static_cast<std::size_t>(std::floor(pos_hi));

    if (idx_hi <= idx_lo + 1U) {
        std::sort(values.begin(), values.end());
        return {checked_linear_percentile(values, lo_pct),
                checked_linear_percentile(values, hi_pct)};
    }

    std::nth_element(values.begin(),
                     values.begin() + static_cast<std::ptrdiff_t>(idx_lo),
                     values.end());
    const double v_lo0 = values[idx_lo];
    const double v_lo1 = *std::min_element(
        values.begin() + static_cast<std::ptrdiff_t>(idx_lo + 1U),
        values.end());
    const double w_lo = pos_lo - std::floor(pos_lo);
    const double interp_lo = v_lo0 * (1.0 - w_lo) + v_lo1 * w_lo;

    std::nth_element(values.begin() + static_cast<std::ptrdiff_t>(idx_lo + 1U),
                     values.begin() + static_cast<std::ptrdiff_t>(idx_hi),
                     values.end());
    const double v_hi0 = values[idx_hi];
    double interp_hi = v_hi0;
    if (idx_hi < n - 1U) {
        const double v_hi1 = *std::min_element(
            values.begin() + static_cast<std::ptrdiff_t>(idx_hi + 1U),
            values.end());
        const double w_hi = pos_hi - std::floor(pos_hi);
        interp_hi = v_hi0 * (1.0 - w_hi) + v_hi1 * w_hi;
    }

    if (!std::isfinite(interp_lo) || !std::isfinite(interp_hi)) {
        throw input_error{"bootstrap confidence percentile interpolation overflowed"};
    }
    return {interp_lo, interp_hi};
}

std::vector<timestamp> ordinal_index(const std::size_t count) {
    std::vector<timestamp> index;
    index.reserve(count);
    for (std::size_t row = 0U; row < count; ++row) {
        index.push_back(static_cast<timestamp>(row));
    }
    return index;
}

std::mt19937_64 make_engine(const std::optional<std::uint64_t> seed) {
    if (seed.has_value()) {
        return std::mt19937_64{*seed};
    }
    // Unseeded runs are intentionally non-reproducible; only a supplied seed
    // defines the stream the documented results are calibrated against.
    std::random_device device;
    return std::mt19937_64{static_cast<std::uint64_t>(device())};
}

struct bounded_sampler {
    std::uint64_t bound_as_word;
    std::uint64_t threshold;
    std::uint64_t reciprocal;

    explicit bounded_sampler(const std::size_t bound) {
        if (bound == 0U || bound > std::numeric_limits<std::uint64_t>::max()) {
            throw input_error{"bootstrap sample size is not representable"};
        }
        bound_as_word = static_cast<std::uint64_t>(bound);
        threshold = (std::uint64_t{0} - bound_as_word) % bound_as_word;
        reciprocal = bound_as_word > 1U
                         ? std::numeric_limits<std::uint64_t>::max() / bound_as_word
                         : 0U;
    }

    std::size_t operator()(std::mt19937_64& engine) const noexcept {
        std::uint64_t word = 0U;
        do {
            word = engine();
        } while (word < threshold);
        if (bound_as_word <= 1U) {
            return 0U;
        }
#if defined(__SIZEOF_INT128__)
        const auto q = static_cast<std::uint64_t>(
            (static_cast<unsigned __int128>(word) * reciprocal) >> 64U);
        std::uint64_t r = word - q * bound_as_word;
        if (r >= bound_as_word) {
            r -= bound_as_word;
        }
        return static_cast<std::size_t>(r);
#else
        return static_cast<std::size_t>(word % bound_as_word);
#endif
    }
};

void validate_draw_indices(
    const std::span<const std::vector<std::size_t>> draw_indices,
    const std::size_t population_size) {
    for (const auto& draw : draw_indices) {
        if (draw.size() != population_size) {
            throw input_error{
                "bootstrap draw length must match the NaN-cleaned input population"};
        }
        for (const std::size_t index : draw) {
            if (index >= population_size) {
                throw input_error{
                    "bootstrap draw index is outside the NaN-cleaned input population"};
            }
        }
    }
}

double checked_mean_slow(const std::span<const double> values) {
    double mean = 0.0;
    for (std::size_t position = 0U; position < values.size(); ++position) {
        const double count = static_cast<double>(position + 1U);
        if (!std::isfinite(count)) {
            throw input_error{"bootstrap observation count is not finite"};
        }
        const double delta = values[position] - mean;
        if (!std::isfinite(delta)) {
            throw input_error{"bootstrap mean calculation overflowed"};
        }
        mean += delta / count;
        if (!std::isfinite(mean)) {
            throw input_error{"bootstrap mean calculation overflowed"};
        }
    }
    return mean;
}

double checked_sample_standard_deviation_slow(const std::span<const double> values) {
    if (values.size() < 2U) {
        return std::numeric_limits<double>::quiet_NaN();
    }

    double mean = 0.0;
    double sum_of_squared_deviations = 0.0;
    for (std::size_t position = 0U; position < values.size(); ++position) {
        const double count = static_cast<double>(position + 1U);
        if (!std::isfinite(count)) {
            throw input_error{"bootstrap observation count is not finite"};
        }
        const double delta = values[position] - mean;
        if (!std::isfinite(delta)) {
            throw input_error{"bootstrap variance calculation overflowed"};
        }
        const double next_mean = mean + delta / count;
        const double next_delta = values[position] - next_mean;
        const double increment = delta * next_delta;
        const double next_sum = sum_of_squared_deviations + increment;
        if (!std::isfinite(next_mean) || !std::isfinite(next_delta) ||
            !std::isfinite(increment) || !std::isfinite(next_sum)) {
            throw input_error{"bootstrap variance calculation overflowed"};
        }
        mean = next_mean;
        sum_of_squared_deviations = next_sum;
    }

    const double denominator = static_cast<double>(values.size() - 1U);
    const double variance = sum_of_squared_deviations / denominator;
    if (!std::isfinite(variance) || variance < 0.0) {
        throw input_error{"bootstrap variance is not finite"};
    }
    const double standard_deviation = std::sqrt(variance);
    if (!std::isfinite(standard_deviation)) {
        throw input_error{"bootstrap standard deviation is not finite"};
    }
    return standard_deviation;
}

double fast_mean(const std::span<const double> values) {
    if (values.empty()) {
        return 0.0;
    }
    double min_v = values[0];
    double max_v = values[0];
    double sum = 0.0;
    for (const double value : values) {
        min_v = std::fmin(min_v, value);
        max_v = std::fmax(max_v, value);
        sum += value;
    }
    if (min_v == max_v) {
        return min_v;
    }
    const double mean = sum / static_cast<double>(values.size());
    if (!std::isfinite(mean)) {
        return checked_mean_slow(values);
    }
    return mean;
}

std::pair<double, double> fast_mean_and_sample_std(const std::span<const double> values) {
    const std::size_t n = values.size();
    if (n == 0U) {
        return {0.0, std::numeric_limits<double>::quiet_NaN()};
    }
    if (n == 1U) {
        return {values[0], std::numeric_limits<double>::quiet_NaN()};
    }
    double min_v = values[0];
    double max_v = values[0];
    double sum = 0.0;
    for (const double value : values) {
        min_v = std::fmin(min_v, value);
        max_v = std::fmax(max_v, value);
        sum += value;
    }
    if (min_v == max_v) {
        return {min_v, 0.0};
    }
    const double mean = sum / static_cast<double>(n);
    if (!std::isfinite(mean)) {
        return {checked_mean_slow(values),
                checked_sample_standard_deviation_slow(values)};
    }
    double sq_sum = 0.0;
    for (const double value : values) {
        const double dev = value - mean;
        sq_sum += dev * dev;
    }
    const double variance = sq_sum / static_cast<double>(n - 1U);
    if (!std::isfinite(variance) || variance < 0.0) {
        return {checked_mean_slow(values),
                checked_sample_standard_deviation_slow(values)};
    }
    return {mean, std::sqrt(variance)};
}

double checked_mean(const std::span<const double> values, const bool safe_range) {
    return safe_range ? fast_mean(values) : checked_mean_slow(values);
}

double checked_sample_standard_deviation(const std::span<const double> values,
                                         const bool safe_range) {
    return safe_range ? fast_mean_and_sample_std(values).second
                      : checked_sample_standard_deviation_slow(values);
}

double annualized_ratio_from_mean_and_std(const double mean,
                                          const double standard_deviation) {
    if (standard_deviation == 0.0) {
        return mean == 0.0
                   ? std::numeric_limits<double>::quiet_NaN()
                   : std::copysign(std::numeric_limits<double>::infinity(),
                                   mean);
    }
    const double ratio = mean / standard_deviation;
    const double annualized_ratio = ratio * annualization_scale;
    if (!std::isfinite(ratio) || !std::isfinite(annualized_ratio)) {
        throw input_error{"bootstrap ratio calculation overflowed"};
    }
    return annualized_ratio;
}

double statistic_value(const std::span<const double> sample,
                       const bootstrap_statistic statistic,
                       const bool safe_range,
                       std::vector<double>& scratch) {
    switch (statistic) {
    case bootstrap_statistic::mean:
        return checked_mean(sample, safe_range);
    case bootstrap_statistic::sample_standard_deviation:
        return checked_sample_standard_deviation(sample, safe_range);
    case bootstrap_statistic::median: {
        scratch.assign(sample.begin(), sample.end());
        const std::size_t middle = scratch.size() / 2U;
        std::nth_element(scratch.begin(),
                         scratch.begin() + static_cast<std::ptrdiff_t>(middle),
                         scratch.end());
        const double upper = scratch[middle];
        if (scratch.size() % 2U != 0U) {
            return upper;
        }
        const double lower = *std::max_element(
            scratch.begin(),
            scratch.begin() + static_cast<std::ptrdiff_t>(middle));
        return lower / 2.0 + upper / 2.0;
    }
    case bootstrap_statistic::sharpe_ratio: {
        if (sample.size() < 2U) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        if (safe_range) {
            const auto [mean, sd] = fast_mean_and_sample_std(sample);
            return annualized_ratio_from_mean_and_std(mean, sd);
        }
        return annualized_ratio_from_mean_and_std(
            checked_mean_slow(sample),
            checked_sample_standard_deviation_slow(sample));
    }
    case bootstrap_statistic::sortino_ratio: {
        if (sample.size() < 2U) {
            return std::numeric_limits<double>::quiet_NaN();
        }
        scratch.resize(sample.size());
        for (std::size_t i = 0U; i < sample.size(); ++i) {
            scratch[i] = sample[i] > 0.0 ? 0.0 : sample[i];
        }
        const double mean = checked_mean(sample, safe_range);
        const double down_sd =
            checked_sample_standard_deviation(scratch, safe_range);
        return annualized_ratio_from_mean_and_std(mean, down_sd);
    }
    case bootstrap_statistic::minimum:
        return *std::min_element(sample.begin(), sample.end());
    case bootstrap_statistic::maximum:
        return *std::max_element(sample.begin(), sample.end());
    }
    throw input_error{"unknown bootstrap statistic"};
}

struct quad_statistics {
    double mean;
    double std_dev;
    double sharpe;
    double sortino;
};

quad_statistics evaluate_summary_quad(const std::span<const double> sample,
                                      const bool safe_range,
                                      std::vector<double>& scratch) {
    const std::size_t n = sample.size();
    if (n < 2U) {
        const double m = checked_mean(sample, safe_range);
        const double qnan = std::numeric_limits<double>::quiet_NaN();
        return {m, qnan, qnan, qnan};
    }

    if (!safe_range) {
        scratch.resize(n);
        for (std::size_t i = 0U; i < n; ++i) {
            scratch[i] = sample[i] > 0.0 ? 0.0 : sample[i];
        }
        const double mean = checked_mean_slow(sample);
        const double sd = checked_sample_standard_deviation_slow(sample);
        const double down_sd = checked_sample_standard_deviation_slow(scratch);
        return {mean, sd, annualized_ratio_from_mean_and_std(mean, sd),
                annualized_ratio_from_mean_and_std(mean, down_sd)};
    }

    double min_v = sample[0];
    double max_v = sample[0];
    const double first_down = sample[0] > 0.0 ? 0.0 : sample[0];
    double down_min = first_down;
    double down_max = first_down;
    double sum = 0.0;
    double down_sum = 0.0;

    for (std::size_t i = 0U; i < n; ++i) {
        const double value = sample[i];
        min_v = std::fmin(min_v, value);
        max_v = std::fmax(max_v, value);
        sum += value;
        const double dv = value > 0.0 ? 0.0 : value;
        down_min = std::fmin(down_min, dv);
        down_max = std::fmax(down_max, dv);
        down_sum += dv;
    }

    const bool all_equal = (min_v == max_v);
    const bool down_constant = (down_min == down_max);
    const double inv_n = 1.0 / static_cast<double>(n);
    const double mean = all_equal ? min_v : (sum * inv_n);
    const double down_mean = down_constant ? down_min : (down_sum * inv_n);

    double sq_sum = 0.0;
    double down_sq_sum = 0.0;
    if (!all_equal || !down_constant) {
        for (std::size_t i = 0U; i < n; ++i) {
            const double value = sample[i];
            const double dev = value - mean;
            sq_sum += dev * dev;
            const double dv = value > 0.0 ? 0.0 : value;
            const double ddev = dv - down_mean;
            down_sq_sum += ddev * ddev;
        }
    }

    const double inv_nm1 = 1.0 / static_cast<double>(n - 1U);
    const double sd = all_equal ? 0.0 : std::sqrt(sq_sum * inv_nm1);
    const double down_sd =
        down_constant ? 0.0 : std::sqrt(down_sq_sum * inv_nm1);

    return {mean, sd, annualized_ratio_from_mean_and_std(mean, sd),
            annualized_ratio_from_mean_and_std(mean, down_sd)};
}

double require_finite_summary_value(const double value,
                                    const char* message =
                                        "bootstrap summary requires finite statistics") {
    if (!std::isfinite(value)) {
        throw input_error{message};
    }
    return value;
}

bootstrap_summary_statistic finalize_summary_column(
    const double observed,
    std::vector<double>& dist_values,
    const double alpha) {
    double max_abs = 0.0;
    for (const double v : dist_values) {
        require_finite_summary_value(
            v, "bootstrap summary requires finite generated statistics");
        max_abs = std::fmax(max_abs, std::fabs(v));
    }
    const bool safe_range = max_abs <= fast_moment_safe_bound;
    const double standard_error = require_finite_summary_value(
        checked_sample_standard_deviation(dist_values, safe_range));
    const auto [lower, upper] = checked_two_sided_percentiles(dist_values, alpha);
    return {observed,
            standard_error,
            {require_finite_summary_value(lower),
             require_finite_summary_value(upper)}};
}

}  // namespace

dataframe bootstrap_distribution(const dataframe& returns,
                                 const std::size_t resample_count,
                                 const bootstrap_statistic statistic,
                                 const std::optional<std::uint64_t> seed,
                                 const std::string_view column) {
    try {
        const auto column_name = checked_column_name(column);
        validate_statistic(statistic);
        const auto population =
            retained_population(require_double_column(returns, column_name));
        validate_output_shape(resample_count);

        const bool safe_range = population.max_abs <= fast_moment_safe_bound;
        std::vector<double> results;
        results.reserve(resample_count);
        std::vector<double> sample(population.values.size());
        std::vector<double> scratch;
        scratch.reserve(population.values.size());
        auto engine = make_engine(seed);
        const bounded_sampler sampler{population.values.size()};
        const double* pop_ptr = population.values.data();

        for (std::size_t row = 0U; row < resample_count; ++row) {
            for (double& value : sample) {
                value = pop_ptr[sampler(engine)];
            }
            results.push_back(
                statistic_value(sample, statistic, safe_range, scratch));
        }

        dataframe result;
        result.load_index(ordinal_index(resample_count));
        result.load_column<double>(bootstrap_statistic_column.data(), std::move(results),
                                   hmdf::nan_policy::dont_pad_with_nans);
        return result;
    } catch (const std::bad_alloc&) {
        throw input_error{"bootstrap allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"bootstrap allocation is not representable"};
    }
}

dataframe bootstrap_distribution(
    const dataframe& returns,
    const std::span<const std::vector<std::size_t>> draw_indices,
    const bootstrap_statistic statistic,
    const std::string_view column) {
    try {
        const auto column_name = checked_column_name(column);
        validate_statistic(statistic);
        const auto population =
            retained_population(require_double_column(returns, column_name));
        validate_output_shape(draw_indices.size());
        validate_draw_indices(draw_indices, population.values.size());

        const bool safe_range = population.max_abs <= fast_moment_safe_bound;
        std::vector<double> results;
        results.reserve(draw_indices.size());
        std::vector<double> sample(population.values.size());
        std::vector<double> scratch;
        scratch.reserve(population.values.size());
        const double* pop_ptr = population.values.data();

        for (const auto& draw : draw_indices) {
            for (std::size_t position = 0U; position < draw.size(); ++position) {
                sample[position] = pop_ptr[draw[position]];
            }
            results.push_back(
                statistic_value(sample, statistic, safe_range, scratch));
        }

        dataframe result;
        result.load_index(ordinal_index(draw_indices.size()));
        result.load_column<double>(bootstrap_statistic_column.data(), std::move(results),
                                   hmdf::nan_policy::dont_pad_with_nans);
        return result;
    } catch (const std::bad_alloc&) {
        throw input_error{"bootstrap allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"bootstrap allocation is not representable"};
    }
}

bootstrap_confidence_interval_result bootstrap_confidence_interval(
    const dataframe& returns,
    const std::size_t resample_count,
    const double alpha,
    const bootstrap_statistic statistic,
    const std::optional<std::uint64_t> seed,
    const std::string_view column) {
    validate_confidence_alpha(alpha);
    try {
        const auto distribution = bootstrap_distribution(returns, resample_count, statistic,
                                                         seed, column);
        auto values = finite_bootstrap_values(distribution);
        const auto [lower, upper] = checked_two_sided_percentiles(values, alpha);
        return {lower, upper};
    } catch (const std::bad_alloc&) {
        throw input_error{"bootstrap confidence interval allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"bootstrap confidence interval allocation is not representable"};
    }
}

bootstrap_summary_result bootstrap_summary(const dataframe& returns,
                                           const std::size_t resample_count,
                                           const double alpha,
                                           const std::optional<std::uint64_t> seed,
                                           const std::string_view column) {
    validate_confidence_alpha(alpha);
    if (resample_count < 2U) {
        throw input_error{"bootstrap summary requires at least two resamples"};
    }

    try {
        const auto column_name = checked_column_name(column);
        const auto population =
            retained_population(require_double_column(returns, column_name));
        validate_output_shape(resample_count);

        const bool safe_range = population.max_abs <= fast_moment_safe_bound;
        std::vector<double> scratch;
        scratch.reserve(population.values.size());

        const auto observed =
            evaluate_summary_quad(population.values, safe_range, scratch);
        require_finite_summary_value(observed.mean);
        require_finite_summary_value(observed.std_dev);
        require_finite_summary_value(observed.sharpe);
        require_finite_summary_value(observed.sortino);

        std::vector<double> mean_dist(resample_count);
        std::vector<double> std_dist(resample_count);
        std::vector<double> sharpe_dist(resample_count);
        std::vector<double> sortino_dist(resample_count);

        auto engine = make_engine(seed);
        const bounded_sampler sampler{population.values.size()};
        const std::size_t pop_n = population.values.size();

        if (safe_range && pop_n >= 32U) {
            double pop_down_sum = 0.0;
            for (const double v : population.values) {
                pop_down_sum += (v > 0.0 ? 0.0 : v);
            }
            const double anchor = observed.mean;
            const double down_anchor = pop_down_sum / static_cast<double>(pop_n);
            const double* vals = population.values.data();
            const double inv_n = 1.0 / static_cast<double>(pop_n);
            const double inv_nm1 = 1.0 / static_cast<double>(pop_n - 1U);
            const double fn = static_cast<double>(pop_n);

            for (std::size_t row = 0U; row < resample_count; ++row) {
                double sy0 = 0.0, sy1 = 0.0, sy2 = 0.0, sy3 = 0.0;
                double sq0 = 0.0, sq1 = 0.0, sq2 = 0.0, sq3 = 0.0;
                double sdy0 = 0.0, sdy1 = 0.0, sdy2 = 0.0, sdy3 = 0.0;
                double dsq0 = 0.0, dsq1 = 0.0, dsq2 = 0.0, dsq3 = 0.0;
                double min0 = std::numeric_limits<double>::infinity();
                double min1 = min0;
                double max0 = -std::numeric_limits<double>::infinity();
                double max1 = max0;

                std::size_t i = 0U;
                for (; i + 3U < pop_n; i += 4U) {
                    const double va = vals[sampler(engine)];
                    const double vb = vals[sampler(engine)];
                    const double vc = vals[sampler(engine)];
                    const double vd = vals[sampler(engine)];

                    min0 = std::fmin(min0, std::fmin(va, vb));
                    min1 = std::fmin(min1, std::fmin(vc, vd));
                    max0 = std::fmax(max0, std::fmax(va, vb));
                    max1 = std::fmax(max1, std::fmax(vc, vd));

                    const double ya = va - anchor;
                    const double yb = vb - anchor;
                    const double yc = vc - anchor;
                    const double yd = vd - anchor;
                    sy0 += ya; sy1 += yb; sy2 += yc; sy3 += yd;
                    sq0 += ya * ya; sq1 += yb * yb; sq2 += yc * yc; sq3 += yd * yd;

                    const double dva = std::fmin(va, 0.0);
                    const double dvb = std::fmin(vb, 0.0);
                    const double dvc = std::fmin(vc, 0.0);
                    const double dvd = std::fmin(vd, 0.0);
                    const double dya = dva - down_anchor;
                    const double dyb = dvb - down_anchor;
                    const double dyc = dvc - down_anchor;
                    const double dyd = dvd - down_anchor;
                    sdy0 += dya; sdy1 += dyb; sdy2 += dyc; sdy3 += dyd;
                    dsq0 += dya * dya; dsq1 += dyb * dyb;
                    dsq2 += dyc * dyc; dsq3 += dyd * dyd;
                }
                for (; i < pop_n; ++i) {
                    const double v = vals[sampler(engine)];
                    min0 = std::fmin(min0, v);
                    max0 = std::fmax(max0, v);
                    const double y = v - anchor;
                    sy0 += y;
                    sq0 += y * y;
                    const double dy = std::fmin(v, 0.0) - down_anchor;
                    sdy0 += dy;
                    dsq0 += dy * dy;
                }

                const double min_v = std::fmin(min0, min1);
                const double max_v = std::fmax(max0, max1);
                const double down_min = std::fmin(min_v, 0.0);
                const double down_max = std::fmin(max_v, 0.0);
                const bool all_equal = (min_v == max_v);
                const bool down_constant = (down_min == down_max);

                const double sum_y = (sy0 + sy1) + (sy2 + sy3);
                const double sum_y2 = (sq0 + sq1) + (sq2 + sq3);
                const double sum_dy = (sdy0 + sdy1) + (sdy2 + sdy3);
                const double sum_dy2 = (dsq0 + dsq1) + (dsq2 + dsq3);

                const double y_bar = sum_y * inv_n;
                const double dy_bar = sum_dy * inv_n;
                const double mean = all_equal ? min_v : (anchor + y_bar);
                const double sq_sum = std::fmax(0.0, sum_y2 - fn * y_bar * y_bar);
                const double down_sq_sum =
                    std::fmax(0.0, sum_dy2 - fn * dy_bar * dy_bar);
                const double sd =
                    all_equal ? 0.0 : std::sqrt(sq_sum * inv_nm1);
                const double down_sd =
                    down_constant ? 0.0 : std::sqrt(down_sq_sum * inv_nm1);

                mean_dist[row] = mean;
                std_dist[row] = sd;
                sharpe_dist[row] = annualized_ratio_from_mean_and_std(mean, sd);
                sortino_dist[row] =
                    annualized_ratio_from_mean_and_std(mean, down_sd);
            }
        } else {
            std::vector<double> sample(pop_n);
            const double* pop_ptr = population.values.data();
            for (std::size_t row = 0U; row < resample_count; ++row) {
                for (double& value : sample) {
                    value = pop_ptr[sampler(engine)];
                }
                const auto quad =
                    evaluate_summary_quad(sample, safe_range, scratch);
                mean_dist[row] = quad.mean;
                std_dist[row] = quad.std_dev;
                sharpe_dist[row] = quad.sharpe;
                sortino_dist[row] = quad.sortino;
            }
        }

        bootstrap_summary_result result;
        result.mean =
            finalize_summary_column(observed.mean, mean_dist, alpha);
        result.sample_standard_deviation =
            finalize_summary_column(observed.std_dev, std_dist, alpha);
        result.sharpe_ratio =
            finalize_summary_column(observed.sharpe, sharpe_dist, alpha);
        result.sortino_ratio =
            finalize_summary_column(observed.sortino, sortino_dist, alpha);
        return result;
    } catch (const std::bad_alloc&) {
        throw input_error{"bootstrap summary allocation failed"};
    } catch (const std::length_error&) {
        throw input_error{"bootstrap summary allocation is not representable"};
    }
}

}  // namespace fincore
