#pragma once

#include <fincore/runtime/operations_factor.hpp>

#include <fincore/attribution/brinson.hpp>
#include <fincore/attribution/fama_french.hpp>
#include <fincore/attribution/performance.hpp>
#include <fincore/attribution/style.hpp>
#include <fincore/data/snapshots.hpp>
#include <fincore/error.hpp>
#include <fincore/factor/analysis.hpp>
#include <fincore/factor/calendar.hpp>
#include <fincore/factor/costs.hpp>
#include <fincore/factor/data.hpp>
#include <fincore/factor/exceptions.hpp>
#include <fincore/factor/performance.hpp>
#include <fincore/factor/pit.hpp>
#include <fincore/factor/portfolio.hpp>
#include <fincore/factor/report.hpp>
#include <fincore/factor/timedelta.hpp>
#include <fincore/metrics/perf_attrib.hpp>
#include <fincore/metrics/returns.hpp>
#include <fincore/optimization/frontier.hpp>
#include <fincore/optimization/objectives.hpp>
#include <fincore/optimization/risk_parity.hpp>
#include <fincore/report/models.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>


namespace fincore::runtime_factor_internal {

using schema_entry = std::pair<std::string, std::string>;

const runtime_value& require_value(const runtime_inputs& inputs,
                                   const std::string& name);
const runtime_value* optional_value(const runtime_inputs& inputs,
                                    const std::string& name);
double require_number(const runtime_inputs& inputs, const std::string& name);
std::optional<double> optional_number(const runtime_inputs& inputs,
                                      const std::string& name);
std::int64_t require_integer(const runtime_inputs& inputs,
                             const std::string& name);
std::optional<std::int64_t> optional_integer(const runtime_inputs& inputs,
                                             const std::string& name);
std::size_t optional_size(const runtime_inputs& inputs,
                          const std::string& name, std::size_t fallback);
int require_int(const runtime_inputs& inputs, const std::string& name);
int optional_int(const runtime_inputs& inputs, const std::string& name,
                 int fallback);
bool optional_bool(const runtime_inputs& inputs, const std::string& name,
                   bool fallback);
std::string require_string(const runtime_inputs& inputs,
                           const std::string& name);
std::string optional_string(const runtime_inputs& inputs,
                            const std::string& name,
                            const std::string& fallback);
const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name);
const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name);
bool has_column_of_type(const dataframe& frame, const std::string& name,
                        std::type_index type);
// The returned column is owned by frame and remains valid while frame is alive
// and its column storage is unchanged. The lookup name is not borrowed.
const std::vector<std::string>& require_string_column(const dataframe& frame,
                                                      std::string_view name);
const std::vector<std::string>& require_string_column(const dataframe&& frame,
                                                      std::string_view name) = delete;
std::vector<std::int64_t> int64_values(const dataframe& frame,
                                       const std::string& name);
std::vector<int> int_values(const dataframe& frame, const std::string& name);
std::vector<timestamp> frame_dates(const dataframe& frame);
std::string first_double_column(const dataframe& frame,
                                const std::string& excluded = {});
std::vector<double> double_values(const dataframe& frame,
                                  const std::string& name);
std::vector<double> first_double_values(const dataframe& frame,
                                        const std::string& name);
dataframe make_frame(std::vector<timestamp> index);
std::vector<timestamp> ordinal_index(std::size_t size);
void add_double_column(dataframe& frame, const std::string& name,
                       std::vector<double> values);
void add_int_column(dataframe& frame, const std::string& name,
                    std::vector<int> values);
void add_int64_column(dataframe& frame, const std::string& name,
                      std::vector<std::int64_t> values);
void add_bool_column(dataframe& frame, const std::string& name,
                     std::vector<bool> values);
void add_string_column(dataframe& frame, const std::string& name,
                       std::vector<std::string> values);
dataframe string_list_frame(const std::vector<std::string>& values,
                            const std::string& column = "value");
dataframe int_list_frame(const std::vector<int>& values,
                         const std::string& column = "value");
dataframe timestamp_list_frame(const std::vector<timestamp>& values,
                               const std::string& column = "value");
std::vector<std::string> parse_string_list(const runtime_inputs& inputs,
                                           const std::string& name,
                                           bool required);
std::vector<double> parse_double_list(
    const runtime_inputs& inputs, const std::string& name,
    const std::vector<double>& fallback = {});
std::vector<int> parse_int_list(const runtime_inputs& inputs,
                                const std::string& name,
                                const std::vector<int>& fallback = {});
std::vector<timestamp> parse_timestamp_list(const runtime_inputs& inputs,
                                            const std::string& name,
                                            bool required);
std::int64_t parse_timedelta(const runtime_inputs& inputs,
                             const std::string& name);
trading_calendar calendar_from_inputs(const runtime_inputs& inputs);
factor_series parse_factor_series(const runtime_inputs& inputs,
                                  const std::string& name);
std::vector<factor_weight_row> parse_weight_rows(const runtime_inputs& inputs,
                                                 const std::string& name);
factor_grouping parse_grouping(const runtime_inputs& inputs);
prepared_factor_data parse_prepared_frame(const dataframe& frame,
                                          const std::string& default_label);
prepared_factor_data parse_prepared(const runtime_inputs& inputs,
                                    const std::string& name,
                                    const std::string& default_label);
factor_ic_table parse_ic_table(const runtime_inputs& inputs,
                               const std::string& name);
quantile_return_table parse_quantile_table(const runtime_inputs& inputs,
                                           const std::string& name);
void apply_standard_errors(const runtime_inputs& inputs,
                           quantile_return_table& table);
forward_return_table parse_forward_table(const runtime_inputs& inputs,
                                         const std::string& name);
std::vector<pit_point> parse_pit_points(const runtime_inputs& inputs,
                                        const std::string& name);
std::vector<pit_observation> parse_pit_observations(
    const runtime_inputs& inputs, const std::string& name);

dataframe series_frame(const factor_series_result& result);
dataframe factor_series_frame(const factor_series& series);
dataframe weights_frame(const std::vector<factor_weight_row>& rows);
dataframe prepared_frame(const prepared_factor_data& data,
                         const std::string& horizon = {});
dataframe forward_table_frame(const forward_return_table& table);
dataframe ic_table_frame(const factor_ic_table& table);
dataframe ic_summary_frame(const factor_ic_summary& summary);
dataframe quantile_spread_frame(const quantile_spread_result& result);
dataframe quantile_return_frame(const quantile_return_table& table);
dataframe quantile_date_frame(const quantile_date_return_table& table);
dataframe alpha_beta_frame(const std::vector<factor_alpha_beta_row>& rows);
dataframe event_window_frame(const event_window_result& result);
dataframe quantile_event_frame(
    const std::vector<quantile_event_statistics>& statistics);
dataframe fdr_frame(const fdr_result& result);
dataframe ic_interval_frame(const ic_interval& interval);
dataframe fama_macbeth_frame(const fama_macbeth_result& result);
dataframe ic_inference_frame(const ic_inference_result& result);
dataframe calendar_frame(const trading_calendar& calendar);

report_document make_document(const std::string& domain,
                              const std::string& title);
report_section& add_section(report_document& document, const std::string& key,
                            const std::string& title);
void add_number_metric(report_section& section, const std::string& key,
                       const std::string& label, const std::string& unit,
                       double value);
void add_text_metric(report_section& section, const std::string& key,
                     const std::string& label, const std::string& value);
report_table table_from_frame(const std::string& key, const std::string& title,
                              const dataframe& frame);
void add_table(report_section& section, const std::string& key,
               const std::string& title, const dataframe& frame);
dataframe loading_table_frame(const factor_loading_table& loadings);
factor_loading_table parse_loading_table(const runtime_inputs& inputs,
                                         const std::string& name);
std::vector<std::string> sector_names(const runtime_inputs& inputs,
                                      const std::string& frame_name);
std::vector<std::string_view> views(const std::vector<std::string>& values);
dataframe with_leading_string_column(const dataframe& source,
                                     const std::string& name,
                                     const std::vector<std::string>& values);
factor_analysis_config read_analysis_config(const runtime_inputs& inputs);
quantization_config read_quantization_config(const runtime_inputs& inputs);
prepare_factor_config read_prepare_config(const runtime_inputs& inputs);

std::string input_schema(
    const std::initializer_list<schema_entry>& required,
    const std::initializer_list<schema_entry>& optional = {});

void push_factor_op(
    std::vector<operation_spec>& operations, const std::string& operation_id,
    const std::string& capability_id, const std::string& kernel_symbol,
    const std::string& output_projection, const std::string& schema,
    std::function<runtime_value(const runtime_inputs&)> callable);

void append_attribution_ops(std::vector<operation_spec>& operations);
void append_factor_analysis_lead_op(std::vector<operation_spec>& operations);
void append_factor_prep_ops(std::vector<operation_spec>& operations);
void append_factor_research_ops(std::vector<operation_spec>& operations);
void append_factor_pit_ops_impl(std::vector<operation_spec>& operations);
void append_factor_perf_and_opt_ops(std::vector<operation_spec>& operations);
void append_data_snapshot_ops(std::vector<operation_spec>& operations);

}  // namespace fincore::runtime_factor_internal
