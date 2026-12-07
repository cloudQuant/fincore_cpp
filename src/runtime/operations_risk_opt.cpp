#include "operations_portfolio_internal.hpp"

namespace fincore::runtime_portfolio_internal {

std::string lowercase(std::string value) {
    for (char& character : value) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

const double& require_number(const runtime_inputs& inputs,
                             const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<double>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *value;
}

double optional_number(const runtime_inputs& inputs, const std::string& name,
                       const double fallback) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return fallback;
    }
    const auto* value = std::get_if<double>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *value;
}

std::optional<double> optional_number_value(const runtime_inputs& inputs,
                                            const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return std::nullopt;
    }
    const auto* value = std::get_if<double>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *value;
}

const std::int64_t& require_integer(const runtime_inputs& inputs,
                                    const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<std::int64_t>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *value;
}

std::optional<std::int64_t> optional_integer(const runtime_inputs& inputs,
                                             const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return std::nullopt;
    }
    const auto* value = std::get_if<std::int64_t>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *value;
}

std::size_t to_size(const std::int64_t value, const std::string& name) {
    if (value < 0) {
        throw input_error{"runtime input must be non-negative: " + name};
    }
    return static_cast<std::size_t>(static_cast<std::uint64_t>(value));
}

std::size_t require_size(const runtime_inputs& inputs,
                         const std::string& name) {
    return to_size(require_integer(inputs, name), name);
}

std::size_t optional_size(const runtime_inputs& inputs, const std::string& name,
                          const std::size_t fallback) {
    const auto value = optional_integer(inputs, name);
    return value.has_value() ? to_size(*value, name) : fallback;
}

std::optional<std::size_t> optional_size_value(const runtime_inputs& inputs,
                                               const std::string& name) {
    const auto value = optional_integer(inputs, name);
    if (!value.has_value()) {
        return std::nullopt;
    }
    return to_size(*value, name);
}

bool optional_bool(const runtime_inputs& inputs, const std::string& name,
                   const bool fallback) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return fallback;
    }
    const auto* value = std::get_if<bool>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a boolean: " + name};
    }
    return *value;
}

std::string require_string(const runtime_inputs& inputs,
                           const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<std::string>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a string: " + name};
    }
    return *value;
}

std::string optional_string(const runtime_inputs& inputs,
                            const std::string& name,
                            const std::string& fallback) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return fallback;
    }
    const auto* value = std::get_if<std::string>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a string: " + name};
    }
    return *value;
}

const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<dataframe>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return *value;
}

const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return nullptr;
    }
    const auto* value = std::get_if<dataframe>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return value;
}

std::span<const portfolio_transaction> require_transactions(
    const runtime_inputs& inputs, const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value =
        std::get_if<std::vector<portfolio_transaction>>(&found->second.data);
    if (value == nullptr) {
        throw input_error{
            "runtime input must be a vector of portfolio_transaction: " +
            name};
    }
    return *value;
}


std::vector<std::string> require_string_column(const dataframe& frame,
                                               const std::string& name) {
    if (!has_typed_column<std::string>(frame, name)) {
        throw input_error{"runtime input must contain a string column: " +
                          name};
    }
    const auto& values = frame.get_column<std::string>(name.c_str());
    return {values.begin(), values.end()};
}

std::vector<double> column_or_default(const dataframe& frame,
                                      const std::string& name,
                                      const double fallback) {
    if (!frame.has_column(name.c_str())) {
        return std::vector<double>(frame.get_index().size(), fallback);
    }
    const auto values = require_double_column(frame, name);
    return {values.begin(), values.end()};
}


std::vector<timestamp> ordinal_index(const std::size_t size) {
    std::vector<timestamp> index;
    index.reserve(size);
    for (std::size_t position = 0U; position < size; ++position) {
        index.push_back(static_cast<timestamp>(position));
    }
    return index;
}


operation_spec make_spec(std::string operation_id,
                         std::string capability_id, std::string kernel_symbol,
                         std::string input_schema, const bool deterministic,
                         std::string rng_policy,
                         runtime_callable callable) {
    const auto dot = operation_id.find('.');
    if (dot == std::string::npos || dot == 0U) {
        throw input_error{"operation id must contain a domain"};
    }
    const std::string domain = operation_id.substr(0U, dot);
    operation_spec spec;
    spec.operation_id = operation_id;
    spec.capability_id = std::move(capability_id);
    spec.domain = domain;
    spec.callable = std::move(callable);
    spec.deterministic = deterministic;
    spec.rng_policy = std::move(rng_policy);
    spec.provenance = {{"owner", domain},
                       {"kernel_symbol", std::move(kernel_symbol)},
                       {"source_operation_id", operation_id},
                       {"input_schema", std::move(input_schema)}};
    return spec;
}


namespace {

evt_tail parse_evt_tail(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "lower") {
        return evt_tail::lower;
    }
    if (lower == "upper") {
        return evt_tail::upper;
    }
    throw input_error{"tail must be 'lower' or 'upper'"};
}

evt_model parse_evt_model(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "gpd") {
        return evt_model::gpd;
    }
    if (lower == "gev") {
        return evt_model::gev;
    }
    throw input_error{"model must be 'gpd' or 'gev'"};
}

gpd_estimation_method parse_gpd_method(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "mle") {
        return gpd_estimation_method::mle;
    }
    if (lower == "pwm") {
        return gpd_estimation_method::pwm;
    }
    throw input_error{"gpd method must be 'mle' or 'pwm'"};
}

garch_model parse_garch_model(const std::string& value) {
    auto upper = value;
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](const unsigned char character) {
                       return static_cast<char>(std::toupper(character));
                   });
    if (upper == "GARCH") {
        return garch_model::garch;
    }
    if (upper == "EGARCH") {
        return garch_model::egarch;
    }
    if (upper == "GJRGARCH" || upper == "GJR-GARCH" ||
        upper == "GJR_GARCH") {
        return garch_model::gjr_garch;
    }
    throw input_error{"unknown GARCH model: " + value};
}

risk_forecast_method parse_forecast_method(const std::string& value) {
    const auto lower = lowercase(value);
    if (lower == "historical") {
        return risk_forecast_method::historical;
    }
    if (lower == "evt") {
        return risk_forecast_method::evt;
    }
    if (lower == "garch") {
        return risk_forecast_method::garch;
    }
    throw input_error{"unknown forecast method: " + value};
}


std::string_view backtest_method_name(const risk_backtest_method method) {
    return method == risk_backtest_method::var ? "var" : "es";
}

std::string_view estimate_method_name(const risk_forecast_method method) {
    switch (method) {
    case risk_forecast_method::historical:
        return "historical";
    case risk_forecast_method::evt:
        return "evt";
    case risk_forecast_method::garch:
        return "garch";
    }
    return "historical";
}

std::string_view estimate_status_name(const risk_estimate_status status) {
    switch (status) {
    case risk_estimate_status::ok:
        return "ok";
    case risk_estimate_status::insufficient_data:
        return "insufficient_data";
    case risk_estimate_status::failed:
        return "failed";
    }
    return "failed";
}

dataframe serialize_backtest_result(const risk_backtest_result& result) {
    frame_builder builder(ordinal_index(1U));
    builder.add_string("method",
                       {std::string{backtest_method_name(result.method)}});
    builder.add_double("confidence_level", {result.confidence_level});
    builder.add_double("observations",
                       {static_cast<double>(result.observations)});
    builder.add_double("exceptions",
                       {static_cast<double>(result.exceptions)});
    builder.add_double("expected_exceptions", {result.expected_exceptions});
    builder.add_double("exception_rate", {result.exception_rate});
    builder.add_double("kupiec_lr", {result.kupiec_lr});
    builder.add_double("kupiec_pvalue", {result.kupiec_pvalue});
    builder.add_double("christoffersen_lr", {result.christoffersen_lr});
    builder.add_double("christoffersen_pvalue",
                       {result.christoffersen_pvalue});
    builder.add_string("inputs_digest", {result.inputs_digest});
    builder.add_string("status",
                       {std::string{risk_backtest_status_name(result.status)}});
    for (const auto& [name, value] : result.diagnostics) {
        builder.add_double("diagnostic_" + name, {value});
    }
    return builder.finish();
}

dataframe serialize_risk_estimate(const risk_estimate& estimate) {
    frame_builder builder(ordinal_index(1U));
    builder.add_string(
        "method", {std::string{estimate_method_name(estimate.method)}});
    builder.add_double("confidence_level", {estimate.confidence_level});
    builder.add_double("horizon",
                       {static_cast<double>(estimate.horizon)});
    builder.add_string("sign_convention", {estimate.sign_convention});
    builder.add_double("estimate", {estimate.estimate});
    builder.add_timestamp("forecast_timestamp",
                          {estimate.forecast_timestamp});
    builder.add_bool("has_forecast_timestamp",
                     {estimate.has_forecast_timestamp});
    builder.add_string("inputs_digest", {estimate.inputs_digest});
    builder.add_bool("has_forecast", {estimate.has_forecast});
    builder.add_string("kernel", {estimate.kernel});
    builder.add_string("note", {estimate.note});
    builder.add_string("status",
                       {std::string{estimate_status_name(estimate.status)}});
    for (const auto& [name, value] : estimate.diagnostics) {
        builder.add_double("diagnostic_" + name, {value});
    }
    return builder.finish();
}

dataframe serialize_hill_estimate(const hill_estimate& estimate) {
    const std::size_t rows = estimate.tail_observations.size();
    frame_builder builder(ordinal_index(rows));
    builder.add_double("xi",
                       std::vector<double>(rows, estimate.xi));
    builder.add_double("tail_observation", estimate.tail_observations);
    return builder.finish();
}

dataframe serialize_gpd_parameters(const gpd_parameters& parameters) {
    frame_builder builder(ordinal_index(1U));
    builder.add_double("xi", {parameters.xi});
    builder.add_double("beta", {parameters.beta});
    builder.add_double("threshold", {parameters.threshold});
    builder.add_double("n_exceed",
                       {static_cast<double>(parameters.n_exceed)});
    return builder.finish();
}

dataframe serialize_gev_parameters(const gev_parameters& parameters) {
    frame_builder builder(ordinal_index(1U));
    builder.add_double("xi", {parameters.xi});
    builder.add_double("mu", {parameters.mu});
    builder.add_double("sigma", {parameters.sigma});
    builder.add_double("n_blocks",
                       {static_cast<double>(parameters.n_blocks)});
    return builder.finish();
}

dataframe serialize_extreme_risk(const extreme_risk_result& result) {
    frame_builder builder(ordinal_index(1U));
    builder.add_double("var", {result.var});
    builder.add_double("cvar", {result.cvar});
    builder.add_double("tail_index", {result.tail_index});
    builder.add_double("threshold", {result.threshold});
    builder.add_double("n_exceedances",
                       {static_cast<double>(result.n_exceedances)});
    builder.add_double("alpha", {result.alpha});
    builder.add_double("location",
                       {result.location.value_or(nan)});
    builder.add_double("scale", {result.scale.value_or(nan)});
    builder.add_double(
        "n_blocks",
        {result.n_blocks.has_value()
             ? static_cast<double>(*result.n_blocks)
             : nan});
    return builder.finish();
}

dataframe serialize_garch_forecast(const garch_forecast_result& result) {
    const std::size_t rows = result.forecasts.size();
    frame_builder builder(ordinal_index(rows));
    builder.add_double("forecast", result.forecasts);
    builder.add_double("log_likelihood",
                       std::vector<double>(rows, result.log_likelihood));
    builder.add_bool("converged", std::vector<bool>(rows, result.converged));
    return builder.finish();
}

dataframe serialize_garch_conditional(
    const garch_conditional_estimate& result) {
    const std::size_t rows = result.conditional_variances.size();
    frame_builder builder(ordinal_index(rows));
    builder.add_double("conditional_variance",
                       result.conditional_variances);
    builder.add_double("value", std::vector<double>(rows, result.value));
    builder.add_bool("converged", std::vector<bool>(rows, result.converged));
    return builder.finish();
}


std::vector<int> exception_flags(const dataframe& frame,
                                 const std::string& name) {
    if (has_typed_column<bool>(frame, name)) {
        const auto& values = frame.get_column<bool>(name.c_str());
        std::vector<int> result;
        result.reserve(values.size());
        for (const bool value : values) {
            result.push_back(value ? 1 : 0);
        }
        return result;
    }
    if (has_typed_column<std::int64_t>(frame, name)) {
        const auto& values = frame.get_column<std::int64_t>(name.c_str());
        std::vector<int> result;
        result.reserve(values.size());
        for (const auto value : values) {
            result.push_back(value != 0 ? 1 : 0);
        }
        return result;
    }
    if (has_typed_column<double>(frame, name)) {
        const auto& values = frame.get_column<double>(name.c_str());
        std::vector<int> result;
        result.reserve(values.size());
        for (const double value : values) {
            result.push_back(value != 0.0 ? 1 : 0);
        }
        return result;
    }
    throw input_error{
        "exceptions must be a boolean, integer or double dataframe column"};
}


}  // namespace

void append_risk_operations(std::vector<operation_spec>& operations) {
    // -------------------------------------------------------------------- risk
    operations.push_back(make_spec(
        "risk.backtesting.backtest_es",
        "fincore.risk.backtesting.backtest_es", "backtest_es",
        R"({"required":{"forecast":"dataframe","realized":"dataframe"},"optional":{"confidence_level":"double","n_bootstrap":"integer","seed":"integer"}})",
        false, std::string{seeded_rng}, [](const runtime_inputs& inputs) {
            const auto seed = optional_integer(inputs, "seed");
            return runtime_value(serialize_backtest_result(backtest_es(
                require_frame(inputs, "forecast"),
                require_frame(inputs, "realized"),
                optional_number(inputs, "confidence_level", 0.975),
                optional_size(inputs, "n_bootstrap", 1000U),
                seed.has_value()
                    ? static_cast<std::uint64_t>(*seed)
                    : std::uint64_t{20260817U})));
        }));

    operations.push_back(make_spec(
        "risk.backtesting.backtest_var",
        "fincore.risk.backtesting.backtest_var", "backtest_var",
        R"({"required":{"forecast":"dataframe","realized":"dataframe"},"optional":{"confidence_level":"double","significance":"double"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_backtest_result(backtest_var(
                require_frame(inputs, "forecast"),
                require_frame(inputs, "realized"),
                optional_number(inputs, "confidence_level", 0.99),
                optional_number(inputs, "significance", 0.05))));
        }));

    operations.push_back(make_spec(
        "risk.backtesting.christoffersen_lr",
        "fincore.risk.backtesting.christoffersen_lr", "christoffersen_lr",
        R"({"required":{"exceptions":"dataframe"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const auto flags = exception_flags(
                require_frame(inputs, "exceptions"), "exceptions");
            return runtime_value(christoffersen_lr(flags));
        }));

    operations.push_back(make_spec(
        "risk.calibration.es_calibration_score",
        "fincore.risk.calibration.es_calibration_score",
        "es_calibration_score",
        R"({"required":{"forecast_es":"double","realized":"dataframe","confidence_level":"double"},"optional":{}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            const std::string realized_name = "realized";
            const auto& realized = require_frame(inputs, realized_name);
            const auto column = realized.has_column("realized")
                                    ? std::string{"realized"}
                                    : std::string{"returns"};
            const auto values =
                require_double_column(realized, column);
            return runtime_value(es_calibration_score(
                require_number(inputs, "forecast_es"), values,
                require_number(inputs, "confidence_level")));
        }));

    operations.push_back(make_spec(
        "risk.evt.evt_cvar", "fincore.risk.evt.evt_cvar", "evt_cvar",
        R"({"required":{"data":"dataframe"},"optional":{"alpha":"double","model":"string","tail":"string","threshold":"double","block_size":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(evt_cvar(
                require_frame(inputs, "data"),
                optional_number(inputs, "alpha", 0.05),
                parse_evt_model(optional_string(inputs, "model", "gpd")),
                parse_evt_tail(optional_string(inputs, "tail", "lower")),
                optional_number_value(inputs, "threshold"),
                optional_size_value(inputs, "block_size")));
        }));

    operations.push_back(make_spec(
        "risk.evt.evt_var", "fincore.risk.evt.evt_var", "evt_var",
        R"({"required":{"data":"dataframe"},"optional":{"alpha":"double","model":"string","tail":"string","threshold":"double","block_size":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(evt_var(
                require_frame(inputs, "data"),
                optional_number(inputs, "alpha", 0.05),
                parse_evt_model(optional_string(inputs, "model", "gpd")),
                parse_evt_tail(optional_string(inputs, "tail", "lower")),
                optional_number_value(inputs, "threshold"),
                optional_size_value(inputs, "block_size")));
        }));

    operations.push_back(make_spec(
        "risk.evt.extreme_risk", "fincore.risk.evt.extreme_risk",
        "extreme_risk",
        R"({"required":{"returns":"dataframe"},"optional":{"alpha":"double","tail":"string","model":"string","threshold":"double","block_size":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_extreme_risk(extreme_risk(
                require_frame(inputs, "returns"),
                optional_number(inputs, "alpha", 0.05),
                parse_evt_tail(optional_string(inputs, "tail", "lower")),
                parse_evt_model(optional_string(inputs, "model", "gpd")),
                optional_number_value(inputs, "threshold"),
                optional_size_value(inputs, "block_size"))));
        }));

    operations.push_back(make_spec(
        "risk.evt.gev_fit", "fincore.risk.evt.gev_fit", "gev_fit",
        R"({"required":{"data":"dataframe"},"optional":{"block_size":"integer","tail":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_gev_parameters(gev_fit(
                require_frame(inputs, "data"),
                optional_size_value(inputs, "block_size"),
                parse_evt_tail(optional_string(inputs, "tail", "lower")))));
        }));

    operations.push_back(make_spec(
        "risk.evt.gpd_fit", "fincore.risk.evt.gpd_fit", "gpd_fit",
        R"({"required":{"data":"dataframe"},"optional":{"threshold":"double","method":"string","tail":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_gpd_parameters(gpd_fit(
                require_frame(inputs, "data"),
                optional_number_value(inputs, "threshold"),
                parse_gpd_method(optional_string(inputs, "method", "mle")),
                parse_evt_tail(optional_string(inputs, "tail", "lower")))));
        }));

    operations.push_back(make_spec(
        "risk.evt.hill_estimator", "fincore.risk.evt.hill_estimator",
        "hill_estimator",
        R"({"required":{"data":"dataframe"},"optional":{"threshold":"double","tail":"string"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_hill_estimate(hill_estimator(
                require_frame(inputs, "data"),
                optional_number_value(inputs, "threshold"),
                parse_evt_tail(optional_string(inputs, "tail", "upper")))));
        }));

    operations.push_back(make_spec(
        "risk.garch.conditional_es", "fincore.risk.garch.conditional_es",
        "conditional_es",
        R"({"required":{"returns":"dataframe"},"optional":{"model":"string","alpha":"double","horizon":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_garch_conditional(
                conditional_es(
                    require_frame(inputs, "returns"),
                    parse_garch_model(
                        optional_string(inputs, "model", "GARCH")),
                    optional_number(inputs, "alpha", 0.05),
                    optional_size(inputs, "horizon", 1U))));
        }));

    operations.push_back(make_spec(
        "risk.garch.conditional_var", "fincore.risk.garch.conditional_var",
        "conditional_var",
        R"({"required":{"returns":"dataframe"},"optional":{"model":"string","alpha":"double","horizon":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_garch_conditional(
                conditional_var(
                    require_frame(inputs, "returns"),
                    parse_garch_model(
                        optional_string(inputs, "model", "GARCH")),
                    optional_number(inputs, "alpha", 0.05),
                    optional_size(inputs, "horizon", 1U))));
        }));

    operations.push_back(make_spec(
        "risk.garch.forecast_volatility",
        "fincore.risk.garch.forecast_volatility", "forecast_volatility",
        R"({"required":{"returns":"dataframe"},"optional":{"model":"string","horizon":"integer"}})",
        true, std::string{no_rng}, [](const runtime_inputs& inputs) {
            return runtime_value(serialize_garch_forecast(
                forecast_volatility(
                    require_frame(inputs, "returns"),
                    parse_garch_model(
                        optional_string(inputs, "model", "GARCH")),
                    optional_size(inputs, "horizon", 1U))));
        }));

    const auto forecast_impl = [](const runtime_inputs& inputs,
                                  const bool expected_shortfall) {
        risk_forecast_config config;
        config.method = parse_forecast_method(
            optional_string(inputs, "method", "historical"));
        config.confidence_level =
            optional_number(inputs, "confidence_level", 0.95);
        config.horizon = optional_size(inputs, "horizon", 1U);
        config.garch_kernel = parse_garch_model(
            optional_string(inputs, "garch_kernel", "GARCH"));
        config.evt_kernel = parse_evt_model(
            optional_string(inputs, "evt_kernel", "gpd"));
        config.tail =
            parse_evt_tail(optional_string(inputs, "tail", "lower"));
        config.threshold = optional_number_value(inputs, "threshold");
        config.block_size = optional_size_value(inputs, "block_size");
        const std::string returns_name = "returns";
        const auto& returns = require_frame(inputs, returns_name);
        return runtime_value(serialize_risk_estimate(
            expected_shortfall ? forecast_es(returns, config)
                               : forecast_var(returns, config)));
    };

    operations.push_back(make_spec(
        "risk.models.forecast_es", "fincore.risk.models.forecast_es",
        "forecast_es",
        R"({"required":{"returns":"dataframe"},"optional":{"method":"string","confidence_level":"double","horizon":"integer","garch_kernel":"string","evt_kernel":"string","tail":"string","threshold":"double","block_size":"integer"}})",
        true, std::string{no_rng}, [forecast_impl](const runtime_inputs& inputs) {
            return forecast_impl(inputs, true);
        }));

    operations.push_back(make_spec(
        "risk.models.forecast_var", "fincore.risk.models.forecast_var",
        "forecast_var",
        R"({"required":{"returns":"dataframe"},"optional":{"method":"string","confidence_level":"double","horizon":"integer","garch_kernel":"string","evt_kernel":"string","tail":"string","threshold":"double","block_size":"integer"}})",
        true, std::string{no_rng}, [forecast_impl](const runtime_inputs& inputs) {
            return forecast_impl(inputs, false);
        }));

}

}  // namespace fincore::runtime_portfolio_internal
