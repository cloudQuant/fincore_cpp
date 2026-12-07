#include "serialization_internal.hpp"

namespace fincore::runtime_serial_internal {

json_value risk_model_spec_value(const risk_model_spec &spec) {
  std::string_view target;
  switch (spec.forecast_target) {
  case risk_forecast_target::var:
    target = "var";
    break;
  case risk_forecast_target::es:
    target = "es";
    break;
  case risk_forecast_target::pair:
    target = "pair";
    break;
  default:
    throw input_error{"invalid risk forecast target"};
  }
  std::string_view tail;
  switch (spec.tail) {
  case risk_tail::lower:
    tail = "lower";
    break;
  case risk_tail::upper:
    tail = "upper";
    break;
  default:
    throw input_error{"invalid risk tail"};
  }
  return object_of({{"forecast_target", string_value(std::string(target))},
                    {"confidence_level", float64_value(spec.confidence_level)},
                    {"horizon", size_value(spec.horizon)},
                    {"distribution", string_value(spec.distribution)},
                    {"tail", string_value(std::string(tail))},
                    {"sign_convention", string_value(spec.sign_convention)},
                    {"window", size_value(spec.window)},
                    {"refit_cadence", size_value(spec.refit_cadence)},
                    {"model_version", string_value(spec.model_version)}});
}

risk_model_spec parse_risk_model_spec(const json_value &value) {
  exact_keys(value, {"forecast_target", "confidence_level", "horizon",
                     "distribution", "tail", "sign_convention", "window",
                     "refit_cadence", "model_version"});
  risk_model_spec result;
  const auto target = json_string(member(value, "forecast_target"));
  if (target == "var") {
    result.forecast_target = risk_forecast_target::var;
  } else if (target == "es") {
    result.forecast_target = risk_forecast_target::es;
  } else if (target == "pair") {
    result.forecast_target = risk_forecast_target::pair;
  } else {
    invalid_json("unknown risk forecast target");
  }
  result.confidence_level = parse_float64(member(value, "confidence_level"));
  result.horizon = parse_size(member(value, "horizon"));
  result.distribution = json_string(member(value, "distribution"));
  const auto tail = json_string(member(value, "tail"));
  if (tail == "lower") {
    result.tail = risk_tail::lower;
  } else if (tail == "upper") {
    result.tail = risk_tail::upper;
  } else {
    invalid_json("unknown risk tail");
  }
  result.sign_convention = json_string(member(value, "sign_convention"));
  result.window = parse_size(member(value, "window"));
  result.refit_cadence = parse_size(member(value, "refit_cadence"));
  result.model_version = json_string(member(value, "model_version"));
  return result;
}

std::string_view backtest_method_name(const risk_backtest_method method) {
  switch (method) {
  case risk_backtest_method::var:
    return "var";
  case risk_backtest_method::es:
    return "es";
  }
  throw input_error{"invalid risk backtest method"};
}

json_value backtest_value(const risk_backtest_result &value) {
  const auto method = backtest_method_name(value.method);
  std::string_view status;
  switch (value.status) {
  case risk_backtest_status::pass:
    status = "pass";
    break;
  case risk_backtest_status::fail:
    status = "fail";
    break;
  case risk_backtest_status::inconclusive:
    status = "inconclusive";
    break;
  case risk_backtest_status::experimental:
    status = "experimental";
    break;
  default:
    throw input_error{"invalid risk backtest status"};
  }
  json_value::object diagnostics;
  diagnostics.reserve(value.diagnostics.size());
  for (const auto &[key, item] : value.diagnostics) {
    diagnostics.emplace_back(key, float64_value(item));
  }
  return object_of(
      {{"method", string_value(std::string(method))},
       {"confidence_level", float64_value(value.confidence_level)},
       {"observations", size_value(value.observations)},
       {"exceptions", size_value(value.exceptions)},
       {"expected_exceptions", float64_value(value.expected_exceptions)},
       {"exception_rate", float64_value(value.exception_rate)},
       {"kupiec_lr", float64_value(value.kupiec_lr)},
       {"kupiec_pvalue", float64_value(value.kupiec_pvalue)},
       {"christoffersen_lr", float64_value(value.christoffersen_lr)},
       {"christoffersen_pvalue", float64_value(value.christoffersen_pvalue)},
       {"inputs_digest", string_value(value.inputs_digest)},
       {"diagnostics", object_value(std::move(diagnostics))},
       {"status", string_value(std::string(status))}});
}

risk_backtest_result parse_backtest(const json_value &value) {
  exact_keys(value,
             {"method", "confidence_level", "observations", "exceptions",
              "expected_exceptions", "exception_rate", "kupiec_lr",
              "kupiec_pvalue", "christoffersen_lr", "christoffersen_pvalue",
              "inputs_digest", "diagnostics", "status"});
  risk_backtest_result result{};
  const auto method = json_string(member(value, "method"));
  if (method == "var") {
    result.method = risk_backtest_method::var;
  } else if (method == "es") {
    result.method = risk_backtest_method::es;
  } else {
    invalid_json("unknown risk backtest method");
  }
  result.confidence_level = parse_float64(member(value, "confidence_level"));
  result.observations = parse_size(member(value, "observations"));
  result.exceptions = parse_size(member(value, "exceptions"));
  result.expected_exceptions =
      parse_float64(member(value, "expected_exceptions"));
  result.exception_rate = parse_float64(member(value, "exception_rate"));
  result.kupiec_lr = parse_float64(member(value, "kupiec_lr"));
  result.kupiec_pvalue = parse_float64(member(value, "kupiec_pvalue"));
  result.christoffersen_lr = parse_float64(member(value, "christoffersen_lr"));
  result.christoffersen_pvalue =
      parse_float64(member(value, "christoffersen_pvalue"));
  result.inputs_digest = json_string(member(value, "inputs_digest"));
  for (const auto &[key, item] : json_object(member(value, "diagnostics"))) {
    result.diagnostics.emplace(key, parse_float64(item));
  }
  const auto status = json_string(member(value, "status"));
  if (status == "pass") {
    result.status = risk_backtest_status::pass;
  } else if (status == "fail") {
    result.status = risk_backtest_status::fail;
  } else if (status == "inconclusive") {
    result.status = risk_backtest_status::inconclusive;
  } else if (status == "experimental") {
    result.status = risk_backtest_status::experimental;
  } else {
    invalid_json("unknown risk backtest status");
  }
  return result;
}

std::string_view walk_status_name(const walk_forward_status status) {
  switch (status) {
  case walk_forward_status::ok:
    return "ok";
  case walk_forward_status::insufficient_data:
    return "insufficient_data";
  case walk_forward_status::unsupported:
    return "unsupported";
  }
  throw input_error{"invalid walk-forward status"};
}

json_value refit_value(const refit_parameters &fit) {
  return object_of(
      {{"date", string_value(std::to_string(fit.date))},
       {"forecast", float64_value(fit.forecast)},
       {"mean", float64_value(fit.mean)},
       {"standard_deviation", float64_value(fit.standard_deviation)},
       {"n_observations", size_value(fit.n_observations)}});
}

refit_parameters parse_refit(const json_value &value) {
  exact_keys(value, {"date", "forecast", "mean", "standard_deviation",
                     "n_observations"});
  return {signed_integer(member(value, "date")),
          parse_float64(member(value, "forecast")),
          parse_float64(member(value, "mean")),
          parse_float64(member(value, "standard_deviation")),
          parse_size(member(value, "n_observations"))};
}

json_value walk_forward_value(const walk_forward_var_result &result) {
  json_value::array index;
  index.reserve(result.index.size());
  for (const auto date : result.index) {
    index.push_back(string_value(std::to_string(date)));
  }
  json_value::array forecasts;
  forecasts.reserve(result.forecast.size());
  for (const auto value : result.forecast) {
    forecasts.push_back(float64_value(value));
  }
  json_value::array realized;
  realized.reserve(result.realized.size());
  for (const auto value : result.realized) {
    realized.push_back(float64_value(value));
  }
  json_value::array refit_timestamps;
  refit_timestamps.reserve(result.refit_timestamps.size());
  for (const auto date : result.refit_timestamps) {
    refit_timestamps.push_back(string_value(std::to_string(date)));
  }
  json_value::array fits;
  fits.reserve(result.fits.size());
  for (const auto &fit : result.fits) {
    fits.push_back(refit_value(fit));
  }
  return object_of(
      {{"spec", risk_model_spec_value(result.spec)},
       {"index", array_value(std::move(index))},
       {"forecast", array_value(std::move(forecasts))},
       {"realized", array_value(std::move(realized))},
       {"refit_timestamps", array_value(std::move(refit_timestamps))},
       {"fits", array_value(std::move(fits))},
       {"inputs_digest", string_value(result.inputs_digest)},
       {"status", string_value(std::string(walk_status_name(result.status)))},
       {"unsupported_reason", string_value(result.unsupported_reason)},
       {"n_observations", size_value(result.n_observations)},
       {"backtest", backtest_value(result.backtest)},
       {"has_backtest", bool_value(result.has_backtest)}});
}

walk_forward_var_result parse_walk_forward(const json_value &value) {
  exact_keys(value,
             {"spec", "index", "forecast", "realized", "refit_timestamps",
              "fits", "inputs_digest", "status", "unsupported_reason",
              "n_observations", "backtest", "has_backtest"});
  walk_forward_var_result result{};
  result.spec = parse_risk_model_spec(member(value, "spec"));
  for (const auto &item : json_array(member(value, "index"))) {
    result.index.push_back(signed_integer(item));
  }
  for (const auto &item : json_array(member(value, "forecast"))) {
    result.forecast.push_back(parse_float64(item));
  }
  for (const auto &item : json_array(member(value, "realized"))) {
    result.realized.push_back(parse_float64(item));
  }
  for (const auto &item : json_array(member(value, "refit_timestamps"))) {
    result.refit_timestamps.push_back(signed_integer(item));
  }
  for (const auto &item : json_array(member(value, "fits"))) {
    result.fits.push_back(parse_refit(item));
  }
  result.inputs_digest = json_string(member(value, "inputs_digest"));
  const auto status = json_string(member(value, "status"));
  if (status == "ok") {
    result.status = walk_forward_status::ok;
  } else if (status == "insufficient_data") {
    result.status = walk_forward_status::insufficient_data;
  } else if (status == "unsupported") {
    result.status = walk_forward_status::unsupported;
  } else {
    invalid_json("unknown walk-forward status");
  }
  result.unsupported_reason = json_string(member(value, "unsupported_reason"));
  result.n_observations = parse_size(member(value, "n_observations"));
  result.backtest = parse_backtest(member(value, "backtest"));
  result.has_backtest = json_bool(member(value, "has_backtest"));
  return result;
}

json_value forecast_event_value(const risk_forecast_event &event) {
  return object_of({{"date", string_value(std::to_string(event.date))},
                    {"forecast", float64_value(event.forecast)},
                    {"realized", float64_value(event.realized)},
                    {"exception", bool_value(event.exception)},
                    {"refit", bool_value(event.refit)}});
}

risk_forecast_event parse_forecast_event(const json_value &value) {
  exact_keys(value, {"date", "forecast", "realized", "exception", "refit"});
  return {signed_integer(member(value, "date")),
          parse_float64(member(value, "forecast")),
          parse_float64(member(value, "realized")),
          json_bool(member(value, "exception")),
          json_bool(member(value, "refit"))};
}

json_value risk_refit_value(const risk_refit_event &refit) {
  return object_of(
      {{"date", string_value(std::to_string(refit.date))},
       {"forecast", float64_value(refit.forecast)},
       {"mean", float64_value(refit.mean)},
       {"standard_deviation", float64_value(refit.standard_deviation)},
       {"n_observations", size_value(refit.n_observations)}});
}

risk_refit_event parse_risk_refit(const json_value &value) {
  exact_keys(value, {"date", "forecast", "mean", "standard_deviation",
                     "n_observations"});
  return {signed_integer(member(value, "date")),
          parse_float64(member(value, "forecast")),
          parse_float64(member(value, "mean")),
          parse_float64(member(value, "standard_deviation")),
          parse_size(member(value, "n_observations"))};
}

json_value diagnostics_value(const risk_report_diagnostics &diagnostics) {
  return object_of(
      {{"method", string_value(diagnostics.method)},
       {"quantile_method", string_value(diagnostics.quantile_method)},
       {"window", size_value(diagnostics.window)},
       {"refit_cadence", size_value(diagnostics.refit_cadence)},
       {"forecast_count", size_value(diagnostics.forecast_count)},
       {"backtest_status", string_value(diagnostics.backtest_status)},
       {"reason", string_value(diagnostics.reason)},
       {"n_observations", size_value(diagnostics.n_observations)}});
}

risk_report_diagnostics parse_diagnostics(const json_value &value) {
  exact_keys(value,
             {"method", "quantile_method", "window", "refit_cadence",
              "forecast_count", "backtest_status", "reason", "n_observations"});
  risk_report_diagnostics result;
  result.method = json_string(member(value, "method"));
  result.quantile_method = json_string(member(value, "quantile_method"));
  result.window = parse_size(member(value, "window"));
  result.refit_cadence = parse_size(member(value, "refit_cadence"));
  result.forecast_count = parse_size(member(value, "forecast_count"));
  result.backtest_status = json_string(member(value, "backtest_status"));
  result.reason = json_string(member(value, "reason"));
  result.n_observations = parse_size(member(value, "n_observations"));
  return result;
}

json_value risk_validation_report_value(const risk_validation_report &report) {
  if (report.schema_version != risk_validation_report_schema_version) {
    throw input_error{"unsupported risk validation report schema version"};
  }
  json_value::array events;
  events.reserve(report.forecast_events.size());
  for (const auto &event : report.forecast_events) {
    events.push_back(forecast_event_value(event));
  }
  json_value::array refits;
  refits.reserve(report.refits.size());
  for (const auto &refit : report.refits) {
    refits.push_back(risk_refit_value(refit));
  }
  return object_of(
      {{"status", string_value(std::string(walk_status_name(report.status)))},
       {"inputs_digest", string_value(report.inputs_digest)},
       {"specification", risk_model_spec_value(report.specification)},
       {"forecast_events", array_value(std::move(events))},
       {"refits", array_value(std::move(refits))},
       {"diagnostics", diagnostics_value(report.diagnostics)},
       {"has_backtest", bool_value(report.has_backtest)},
       {"backtest", backtest_value(report.backtest)},
       {"traffic_light_zone", string_value(report.traffic_light_zone)},
       {"timestamp_index_name",
        optional_string_value(report.timestamp_index_name)},
       {"timestamp_timezone", optional_string_value(report.timestamp_timezone)},
       {"disclosure", string_value(report.disclosure)},
       {"schema_version",
        number_value(std::to_string(report.schema_version))}});
}

risk_validation_report parse_risk_validation_report(const json_value &value) {
  exact_keys(value, {"status", "inputs_digest", "specification",
                     "forecast_events", "refits", "diagnostics", "has_backtest",
                     "backtest", "traffic_light_zone", "timestamp_index_name",
                     "timestamp_timezone", "disclosure", "schema_version"});
  risk_validation_report result;
  const auto status = json_string(member(value, "status"));
  if (status == "ok") {
    result.status = walk_forward_status::ok;
  } else if (status == "insufficient_data") {
    result.status = walk_forward_status::insufficient_data;
  } else if (status == "unsupported") {
    result.status = walk_forward_status::unsupported;
  } else {
    invalid_json("unknown risk validation status");
  }
  result.inputs_digest = json_string(member(value, "inputs_digest"));
  result.specification = parse_risk_model_spec(member(value, "specification"));
  for (const auto &item : json_array(member(value, "forecast_events"))) {
    result.forecast_events.push_back(parse_forecast_event(item));
  }
  for (const auto &item : json_array(member(value, "refits"))) {
    result.refits.push_back(parse_risk_refit(item));
  }
  result.diagnostics = parse_diagnostics(member(value, "diagnostics"));
  result.has_backtest = json_bool(member(value, "has_backtest"));
  result.backtest = parse_backtest(member(value, "backtest"));
  result.traffic_light_zone = json_string(member(value, "traffic_light_zone"));
  result.timestamp_index_name =
      parse_optional_string(member(value, "timestamp_index_name"));
  result.timestamp_timezone =
      parse_optional_string(member(value, "timestamp_timezone"));
  result.disclosure = json_string(member(value, "disclosure"));
  result.schema_version = small_integer(member(value, "schema_version"));
  if (result.schema_version != risk_validation_report_schema_version) {
    invalid_json("unsupported risk validation report schema version");
  }
  return result;
}

json_value
transactions_value(const std::vector<portfolio_transaction> &transactions) {
  json_value::array result;
  result.reserve(transactions.size());
  for (const auto &transaction : transactions) {
    result.push_back(
        object_of({{"date", string_value(std::to_string(transaction.date))},
                   {"symbol", string_value(transaction.symbol)},
                   {"amount", float64_value(transaction.amount)},
                   {"price", float64_value(transaction.price)}}));
  }
  return array_value(std::move(result));
}

std::vector<portfolio_transaction> parse_transactions(const json_value &value) {
  std::vector<portfolio_transaction> result;
  for (const auto &item : json_array(value)) {
    exact_keys(item, {"date", "symbol", "amount", "price"});
    result.push_back({signed_integer(member(item, "date")),
                      json_string(member(item, "symbol")),
                      parse_float64(member(item, "amount")),
                      parse_float64(member(item, "price"))});
  }
  return result;
}

template <typename T>
json_value dataframe_column_values(const dataframe &frame,
                                   const std::string &name) {
  const auto &values = frame.get_column<T>(name.c_str());
  json_value::array result;
  result.reserve(values.size());
  for (const auto &item : values) {
    if constexpr (std::is_same_v<T, bool>) {
      result.push_back(bool_value(static_cast<bool>(item)));
    } else if constexpr (std::is_same_v<T, float>) {
      result.push_back(float32_value(item));
    } else if constexpr (std::is_same_v<T, double>) {
      result.push_back(float64_value(item));
    } else if constexpr (std::is_integral_v<T>) {
      result.push_back(integer_column_value(static_cast<T>(item)));
    } else if constexpr (std::is_same_v<T, std::string>) {
      result.push_back(string_value(item));
    }
  }
  return array_value(std::move(result));
}

std::string dataframe_column_type(const std::type_index type) {
#define FINCORE_RUNTIME_COLUMN_TYPE(Type, Label)                               \
  if (type == std::type_index(typeid(Type))) {                                 \
    return Label;                                                              \
  }
  FINCORE_RUNTIME_COLUMN_TYPE(bool, "bool")
  FINCORE_RUNTIME_COLUMN_TYPE(char, "char")
  FINCORE_RUNTIME_COLUMN_TYPE(signed char, "signed_char")
  FINCORE_RUNTIME_COLUMN_TYPE(unsigned char, "unsigned_char")
  FINCORE_RUNTIME_COLUMN_TYPE(short, "short")
  FINCORE_RUNTIME_COLUMN_TYPE(unsigned short, "unsigned_short")
  FINCORE_RUNTIME_COLUMN_TYPE(int, "int")
  FINCORE_RUNTIME_COLUMN_TYPE(unsigned int, "unsigned_int")
  FINCORE_RUNTIME_COLUMN_TYPE(long, "long")
  FINCORE_RUNTIME_COLUMN_TYPE(unsigned long, "unsigned_long")
  FINCORE_RUNTIME_COLUMN_TYPE(long long, "long_long")
  FINCORE_RUNTIME_COLUMN_TYPE(unsigned long long, "unsigned_long_long")
  FINCORE_RUNTIME_COLUMN_TYPE(float, "float")
  FINCORE_RUNTIME_COLUMN_TYPE(double, "double")
  FINCORE_RUNTIME_COLUMN_TYPE(std::string, "string")
#undef FINCORE_RUNTIME_COLUMN_TYPE
  throw input_error{"unsupported runtime dataframe column type"};
}

json_value dataframe_column_value(const dataframe &frame,
                                  const std::string &name,
                                  const std::type_index type) {
#define FINCORE_RUNTIME_COLUMN_VALUE(Type, Label)                              \
  if (type == std::type_index(typeid(Type))) {                                 \
    return object_of(                                                          \
        {{"name", string_value(name)},                                         \
         {"type", string_value(Label)},                                        \
         {"values", dataframe_column_values<Type>(frame, name)}});             \
  }
  FINCORE_RUNTIME_COLUMN_VALUE(bool, "bool")
  FINCORE_RUNTIME_COLUMN_VALUE(char, "char")
  FINCORE_RUNTIME_COLUMN_VALUE(signed char, "signed_char")
  FINCORE_RUNTIME_COLUMN_VALUE(unsigned char, "unsigned_char")
  FINCORE_RUNTIME_COLUMN_VALUE(short, "short")
  FINCORE_RUNTIME_COLUMN_VALUE(unsigned short, "unsigned_short")
  FINCORE_RUNTIME_COLUMN_VALUE(int, "int")
  FINCORE_RUNTIME_COLUMN_VALUE(unsigned int, "unsigned_int")
  FINCORE_RUNTIME_COLUMN_VALUE(long, "long")
  FINCORE_RUNTIME_COLUMN_VALUE(unsigned long, "unsigned_long")
  FINCORE_RUNTIME_COLUMN_VALUE(long long, "long_long")
  FINCORE_RUNTIME_COLUMN_VALUE(unsigned long long, "unsigned_long_long")
  FINCORE_RUNTIME_COLUMN_VALUE(float, "float")
  FINCORE_RUNTIME_COLUMN_VALUE(double, "double")
  FINCORE_RUNTIME_COLUMN_VALUE(std::string, "string")
#undef FINCORE_RUNTIME_COLUMN_VALUE
  throw input_error{"unsupported runtime dataframe column type: " + name};
}

json_value dataframe_value(const dataframe &frame) {
  const auto &index = frame.get_index();
  if (index.size() >
      static_cast<std::size_t>(std::numeric_limits<std::uint64_t>::max())) {
    throw input_error{"runtime dataframe index is too large"};
  }
  json_value::array encoded_index;
  encoded_index.reserve(index.size());
  for (const auto item : index) {
    encoded_index.push_back(string_value(std::to_string(item)));
  }

  const auto columns =
      frame.get_columns_info<bool, char, signed char, unsigned char, short,
                             unsigned short, int, unsigned int, long,
                             unsigned long, long long, unsigned long long,
                             float, double, std::string>();
  if (columns.size() != frame.shape().second) {
    throw input_error{"unsupported runtime dataframe column type"};
  }
  json_value::array encoded_columns;
  encoded_columns.reserve(columns.size());
  for (const auto &info : columns) {
    const std::string name{std::get<0>(info).c_str()};
    const std::size_t column_size = std::get<1>(info);
    if (column_size > index.size()) {
      throw input_error{"runtime dataframe column exceeds row count: " + name};
    }
    const auto type = std::get<2>(info);
    static_cast<void>(dataframe_column_type(type));
    encoded_columns.push_back(dataframe_column_value(frame, name, type));
  }
  return object_of({{"index", array_value(std::move(encoded_index))},
                    {"columns", array_value(std::move(encoded_columns))}});
}

template <typename T>
typename dataframe::template StlVecType<T>
parse_dataframe_values(const json_value &value) {
  typename dataframe::template StlVecType<T> result;
  const auto &input = json_array(value);
  result.reserve(input.size());
  for (const auto &item : input) {
    if constexpr (std::is_same_v<T, bool>) {
      result.push_back(json_bool(item));
    } else if constexpr (std::is_same_v<T, float>) {
      result.push_back(parse_float32(item));
    } else if constexpr (std::is_same_v<T, double>) {
      result.push_back(parse_float64(item));
    } else if constexpr (std::is_integral_v<T>) {
      result.push_back(parse_integer_column<T>(item));
    } else if constexpr (std::is_same_v<T, std::string>) {
      result.push_back(json_string(item));
    }
  }
  return result;
}

template <typename T>
void load_dataframe_column(dataframe &frame, const std::string &name,
                           const json_value &values) {
  auto decoded = parse_dataframe_values<T>(values);
  frame.load_column<T>(name.c_str(), std::move(decoded),
                       hmdf::nan_policy::dont_pad_with_nans);
}

void load_dataframe_column_by_type(dataframe &frame, const std::string &name,
                                   const std::string_view type,
                                   const json_value &values) {
#define FINCORE_RUNTIME_LOAD_COLUMN(Label, Type)                               \
  if (type == Label) {                                                         \
    load_dataframe_column<Type>(frame, name, values);                          \
    return;                                                                    \
  }
  FINCORE_RUNTIME_LOAD_COLUMN("bool", bool)
  FINCORE_RUNTIME_LOAD_COLUMN("char", char)
  FINCORE_RUNTIME_LOAD_COLUMN("signed_char", signed char)
  FINCORE_RUNTIME_LOAD_COLUMN("unsigned_char", unsigned char)
  FINCORE_RUNTIME_LOAD_COLUMN("short", short)
  FINCORE_RUNTIME_LOAD_COLUMN("unsigned_short", unsigned short)
  FINCORE_RUNTIME_LOAD_COLUMN("int", int)
  FINCORE_RUNTIME_LOAD_COLUMN("unsigned_int", unsigned int)
  FINCORE_RUNTIME_LOAD_COLUMN("long", long)
  FINCORE_RUNTIME_LOAD_COLUMN("unsigned_long", unsigned long)
  FINCORE_RUNTIME_LOAD_COLUMN("long_long", long long)
  FINCORE_RUNTIME_LOAD_COLUMN("unsigned_long_long", unsigned long long)
  FINCORE_RUNTIME_LOAD_COLUMN("float", float)
  FINCORE_RUNTIME_LOAD_COLUMN("double", double)
  FINCORE_RUNTIME_LOAD_COLUMN("string", std::string)
#undef FINCORE_RUNTIME_LOAD_COLUMN
  invalid_json("unknown dataframe column type");
}

dataframe parse_dataframe(const json_value &value) {
  exact_keys(value, {"index", "columns"});
  const auto &index_values = json_array(member(value, "index"));
  std::vector<timestamp> index;
  index.reserve(index_values.size());
  for (const auto &item : index_values) {
    index.push_back(signed_integer(item));
  }
  dataframe result;
  result.load_index(index.begin(), index.end());

  std::set<std::string> names;
  for (const auto &column : json_array(member(value, "columns"))) {
    exact_keys(column, {"name", "type", "values"});
    const auto name = json_string(member(column, "name"));
    if (!names.insert(name).second) {
      invalid_json("duplicate dataframe column name");
    }
    if (name == "INDEX" || name.find('\0') != std::string::npos ||
        name.size() > 62U) {
      invalid_json("dataframe column name cannot be represented natively");
    }
    const auto type = json_string(member(column, "type"));
    const auto &values = member(column, "values");
    if (json_array(values).size() > index.size()) {
      invalid_json("dataframe column exceeds index length");
    }
    load_dataframe_column_by_type(result, name, type, values);
  }
  return result;
}


}  // namespace fincore::runtime_serial_internal
