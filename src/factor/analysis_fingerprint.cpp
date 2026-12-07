#include <fincore/factor/analysis.hpp>

#include <fincore/detail/digest.hpp>
#include <fincore/detail/factor_compute.hpp>
#include <fincore/factor/exceptions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "analysis_internal.hpp"

namespace fincore {
namespace {

class fingerprint_sink {
public:
    void u64(const std::uint64_t value) {
        if (used_ + 8U > buffer_.size()) {
            flush();
        }
        std::uint8_t* p = buffer_.data() + used_;
        p[0] = static_cast<std::uint8_t>((value >> 56U) & 0xffU);
        p[1] = static_cast<std::uint8_t>((value >> 48U) & 0xffU);
        p[2] = static_cast<std::uint8_t>((value >> 40U) & 0xffU);
        p[3] = static_cast<std::uint8_t>((value >> 32U) & 0xffU);
        p[4] = static_cast<std::uint8_t>((value >> 24U) & 0xffU);
        p[5] = static_cast<std::uint8_t>((value >> 16U) & 0xffU);
        p[6] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
        p[7] = static_cast<std::uint8_t>(value & 0xffU);
        used_ += 8U;
    }

    void i64(const std::int64_t value) {
        u64(static_cast<std::uint64_t>(value));
    }

    void size(const std::size_t value) {
        u64(static_cast<std::uint64_t>(value));
    }

    void double_value(const double value) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u64(bits);
    }

    void text(const std::string_view value) {
        u64(static_cast<std::uint64_t>(value.size()));
        if (!value.empty()) {
            write(std::span<const std::uint8_t>(
                reinterpret_cast<const std::uint8_t*>(value.data()),
                value.size()));
        }
    }

    void write(const std::span<const std::uint8_t> data) {
        if (data.size() >= buffer_.size()) {
            flush();
            hasher_.update(data);
            return;
        }
        if (used_ + data.size() > buffer_.size()) {
            flush();
        }
        std::memcpy(buffer_.data() + used_, data.data(), data.size());
        used_ += data.size();
    }

    std::string finish() {
        flush();
        return hasher_.finish_hex();
    }

private:
    void flush() {
        if (used_ > 0U) {
            hasher_.update(
                std::span<const std::uint8_t>(buffer_.data(), used_));
            used_ = 0U;
        }
    }

    detail::sha256_hasher hasher_;
    std::array<std::uint8_t, 65536> buffer_{};
    std::size_t used_ = 0U;
};

std::string fingerprint_of(const prepared_factor_data& data,
                           const factor_analysis_config& config,
                           const std::vector<std::string>& selected_periods,
                           const dataframe* event_returns,
                           const int event_before, const int event_after) {
    fingerprint_sink sink;
    const auto append_u64 = [&sink](const std::uint64_t value) {
        sink.u64(value);
    };
    const auto append_i64 = [&sink](const std::int64_t value) {
        sink.i64(value);
    };
    const auto append_size = [&sink](const std::size_t value) {
        sink.size(value);
    };
    const auto append_double = [&sink](const double value) {
        sink.double_value(value);
    };
    const auto append_text = [&sink](const std::string_view text) {
        sink.text(text);
    };
    static_assert(sizeof(double) == sizeof(std::uint64_t));
    append_text("fincore.factor-analysis.result-fingerprint");
    append_u64(factor_analysis_fingerprint_version);
    append_text("event-input-policy/double-columns-only/v1");

    append_u64(config.long_short ? 1U : 0U);
    append_u64(config.group_neutral ? 1U : 0U);
    append_u64(config.equal_weight ? 1U : 0U);
    append_u64(config.by_group ? 1U : 0U);
    append_u64(config.include_portfolio_inputs ? 1U : 0U);
    append_text(config.portfolio_benchmark_period);
    append_size(config.periods.size());
    for (const auto& period : config.periods) {
        append_text(period);
    }
    append_size(selected_periods.size());
    for (const auto& period : selected_periods) {
        append_text(period);
    }
    append_size(config.turnover_periods.size());
    for (const int lag : config.turnover_periods) {
        append_i64(lag);
    }
    append_size(config.time_aggregation.size());
    for (const auto& frequency : config.time_aggregation) {
        append_text(frequency);
    }

    append_size(data.forward_labels.size());
    for (const auto& label : data.forward_labels) {
        append_text(label);
    }
    append_size(data.loss_report.input_count);
    append_size(data.loss_report.finite_factor_count);
    append_size(data.loss_report.forward_returns_count);
    append_size(data.loss_report.binning_count);
    append_double(data.loss_report.factor_input_loss);
    append_double(data.loss_report.forward_returns_loss);
    append_double(data.loss_report.binning_loss);
    append_double(data.loss_report.total_loss);

    append_size(data.rows.size());
    for (const auto& row : data.rows) {
        append_i64(row.date);
        append_text(row.asset);
        append_double(row.factor);
        append_i64(row.quantile);
        append_u64(row.has_group ? 1U : 0U);
        append_text(row.group);
        append_size(row.forward_returns.size());
        for (const double value : row.forward_returns) {
            append_double(value);
        }
    }
    append_u64(event_returns != nullptr ? 1U : 0U);

    if (event_returns != nullptr) {
        const auto [row_count, column_count] = event_returns->shape();
        const auto columns = event_returns->get_columns_info<double>();
        append_i64(event_before);
        append_i64(event_after);
        append_size(row_count);
        append_size(column_count);
        append_size(event_returns->get_index().size());
        for (const timestamp date : event_returns->get_index()) {
            append_i64(date);
        }
        append_size(columns.size());
        for (const auto& info : columns) {
            const std::string name{std::get<0>(info).c_str()};
            append_text("double");
            append_text(name);
            append_size(std::get<1>(info));
            for (const double value :
                 event_returns->get_column<double>(name.c_str())) {
                append_double(value);
            }
        }
    }
    return sink.finish();
}


}  // namespace

namespace factor_analysis_internal {

std::string compute_analysis_fingerprint(
    const prepared_factor_data& data, const factor_analysis_config& config,
    const std::vector<std::string>& selected_periods,
    const dataframe* event_returns, const int event_before,
    const int event_after) {
    return fingerprint_of(data, config, selected_periods, event_returns,
                          event_before, event_after);
}

}  // namespace factor_analysis_internal

namespace detail {

std::string factor_fingerprint_for_benchmark(
    const prepared_factor_data& data,
    const factor_analysis_config& config) {
    const auto periods =
        factor_analysis_internal::selected_periods_checked(data, config.periods);
    return fingerprint_of(data, config, periods, nullptr, 0, 0);
}

}  // namespace detail

}  // namespace fincore
