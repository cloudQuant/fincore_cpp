#include "runtime_internal.hpp"

namespace fincore::runtime_internal {

std::string digest_text(const std::string& text) {
    return detail::sha256_hex(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

void validate_non_empty_keys(const runtime_inputs& values,
                             const std::string_view map_name) {
    for (const auto& entry : values) {
        if (entry.first.empty()) {
            throw input_error{std::string(map_name) +
                              " keys must be non-empty strings"};
        }
    }
}

std::string runtime_map_digest(const std::string_view map_type,
                               const runtime_inputs& values) {
    std::string payload;
    payload += std::to_string(map_type.size());
    payload.push_back(':');
    payload.append(map_type);
    payload += std::to_string(values.size());
    payload.push_back(':');
    std::size_t index = 0U;
    for (const auto& entry : values) {
        const auto append = [&payload](const std::string_view value) {
            payload += std::to_string(value.size());
            payload.push_back(':');
            payload.append(value);
        };
        append(std::to_string(index++));
        append(entry.first);
        append(runtime_value_digest(entry.second));
    }
    return digest_text(payload);
}


}  // namespace fincore::runtime_internal

namespace fincore {
using runtime_internal::digest_text;
using runtime_internal::runtime_map_digest;
using runtime_internal::validate_non_empty_keys;

namespace {

class typed_digest_builder {
  public:
    explicit typed_digest_builder(const std::string_view type) {
        append("runtime_type", 't', type);
    }

    void string_field(const std::string_view name,
                      const std::string_view value) {
        append(name, 's', value);
    }

    void bool_field(const std::string_view name, const bool value) {
        append(name, 'b', value ? "1" : "0");
    }

    void signed_field(const std::string_view name, const std::int64_t value) {
        append(name, 'i', std::to_string(value));
    }

    void unsigned_field(const std::string_view name,
                        const std::uint64_t value) {
        append(name, 'u', std::to_string(value));
    }

    void size_field(const std::string_view name, const std::size_t value) {
        unsigned_field(name, static_cast<std::uint64_t>(value));
    }

    void enum_field(const std::string_view name, const int value) {
        append(name, 'e', std::to_string(value));
    }

    void double_field(const std::string_view name, const double value) {
        std::uint64_t bits = 0U;
        static_assert(sizeof(bits) == sizeof(value));
        std::memcpy(&bits, &value, sizeof(bits));
        append(name, 'f', std::to_string(bits));
    }

    void float_field(const std::string_view name, const float value) {
        std::uint32_t bits = 0U;
        static_assert(sizeof(bits) == sizeof(value));
        std::memcpy(&bits, &value, sizeof(bits));
        append(name, 'g', std::to_string(bits));
    }

    void optional_string_field(
        const std::string_view name,
        const std::optional<std::string>& value) {
        bool_field(std::string(name) + ".present", value.has_value());
        if (value.has_value()) {
            string_field(name, *value);
        }
    }

    std::string finish() const { return digest_text(payload_); }

  private:
    void append(const std::string_view name, const char type,
                const std::string_view value) {
        payload_ += std::to_string(name.size());
        payload_.push_back(':');
        payload_.append(name);
        payload_.push_back(type);
        payload_ += std::to_string(value.size());
        payload_.push_back(':');
        payload_.append(value);
        payload_.push_back(';');
    }

    std::string payload_;
};


std::string indexed_field(const std::string_view prefix,
                          const std::size_t index,
                          const std::string_view suffix) {
    return std::string(prefix) + "[" + std::to_string(index) + "]." +
           std::string(suffix);
}

void append_risk_model_spec(typed_digest_builder& digest,
                            const std::string_view prefix,
                            const risk_model_spec& spec) {
    const std::string field(prefix);
    digest.enum_field(field + ".forecast_target",
                      static_cast<int>(spec.forecast_target));
    digest.double_field(field + ".confidence_level", spec.confidence_level);
    digest.size_field(field + ".horizon", spec.horizon);
    digest.string_field(field + ".distribution", spec.distribution);
    digest.enum_field(field + ".tail", static_cast<int>(spec.tail));
    digest.string_field(field + ".sign_convention", spec.sign_convention);
    digest.size_field(field + ".window", spec.window);
    digest.size_field(field + ".refit_cadence", spec.refit_cadence);
    digest.string_field(field + ".model_version", spec.model_version);
}

void append_risk_backtest(typed_digest_builder& digest,
                          const std::string_view prefix,
                          const risk_backtest_result& result) {
    const std::string field(prefix);
    digest.enum_field(field + ".method", static_cast<int>(result.method));
    digest.double_field(field + ".confidence_level", result.confidence_level);
    digest.size_field(field + ".observations", result.observations);
    digest.size_field(field + ".exceptions", result.exceptions);
    digest.double_field(field + ".expected_exceptions",
                        result.expected_exceptions);
    digest.double_field(field + ".exception_rate", result.exception_rate);
    digest.double_field(field + ".kupiec_lr", result.kupiec_lr);
    digest.double_field(field + ".kupiec_pvalue", result.kupiec_pvalue);
    digest.double_field(field + ".christoffersen_lr",
                        result.christoffersen_lr);
    digest.double_field(field + ".christoffersen_pvalue",
                        result.christoffersen_pvalue);
    digest.string_field(field + ".inputs_digest", result.inputs_digest);
    digest.size_field(field + ".diagnostics.size",
                      result.diagnostics.size());
    std::size_t diagnostic_index = 0U;
    for (const auto& entry : result.diagnostics) {
        const auto diagnostic_field =
            indexed_field(field + ".diagnostics", diagnostic_index, "key");
        digest.string_field(diagnostic_field, entry.first);
        digest.double_field(indexed_field(field + ".diagnostics",
                                          diagnostic_index, "value"),
                            entry.second);
        ++diagnostic_index;
    }
    digest.enum_field(field + ".status", static_cast<int>(result.status));
}

void append_walk_forward_result(typed_digest_builder& digest,
                                const walk_forward_var_result& result) {
    append_risk_model_spec(digest, "spec", result.spec);
    digest.size_field("index.size", result.index.size());
    for (std::size_t index = 0U; index < result.index.size(); ++index) {
        digest.signed_field(indexed_field("index", index, "timestamp"),
                            result.index[index]);
    }
    digest.size_field("forecast.size", result.forecast.size());
    for (std::size_t index = 0U; index < result.forecast.size(); ++index) {
        digest.double_field(indexed_field("forecast", index, "value"),
                            result.forecast[index]);
    }
    digest.size_field("realized.size", result.realized.size());
    for (std::size_t index = 0U; index < result.realized.size(); ++index) {
        digest.double_field(indexed_field("realized", index, "value"),
                            result.realized[index]);
    }
    digest.size_field("refit_timestamps.size",
                      result.refit_timestamps.size());
    for (std::size_t index = 0U; index < result.refit_timestamps.size();
         ++index) {
        digest.signed_field(
            indexed_field("refit_timestamps", index, "timestamp"),
            result.refit_timestamps[index]);
    }
    digest.size_field("fits.size", result.fits.size());
    for (std::size_t index = 0U; index < result.fits.size(); ++index) {
        const auto& fit = result.fits[index];
        digest.signed_field(indexed_field("fits", index, "date"), fit.date);
        digest.double_field(indexed_field("fits", index, "forecast"),
                            fit.forecast);
        digest.double_field(indexed_field("fits", index, "mean"), fit.mean);
        digest.double_field(indexed_field("fits", index, "standard_deviation"),
                            fit.standard_deviation);
        digest.size_field(indexed_field("fits", index, "n_observations"),
                          fit.n_observations);
    }
    digest.string_field("inputs_digest", result.inputs_digest);
    digest.enum_field("status", static_cast<int>(result.status));
    digest.string_field("unsupported_reason", result.unsupported_reason);
    digest.size_field("n_observations", result.n_observations);
    append_risk_backtest(digest, "backtest", result.backtest);
    digest.bool_field("has_backtest", result.has_backtest);
}

void append_risk_validation_report(typed_digest_builder& digest,
                                   const risk_validation_report& report) {
    digest.enum_field("status", static_cast<int>(report.status));
    digest.string_field("inputs_digest", report.inputs_digest);
    append_risk_model_spec(digest, "specification", report.specification);
    digest.size_field("forecast_events.size", report.forecast_events.size());
    for (std::size_t index = 0U; index < report.forecast_events.size();
         ++index) {
        const auto& event = report.forecast_events[index];
        digest.signed_field(indexed_field("forecast_events", index, "date"),
                            event.date);
        digest.double_field(
            indexed_field("forecast_events", index, "forecast"),
            event.forecast);
        digest.double_field(
            indexed_field("forecast_events", index, "realized"),
            event.realized);
        digest.bool_field(
            indexed_field("forecast_events", index, "exception"),
            event.exception);
        digest.bool_field(indexed_field("forecast_events", index, "refit"),
                          event.refit);
    }
    digest.size_field("refits.size", report.refits.size());
    for (std::size_t index = 0U; index < report.refits.size(); ++index) {
        const auto& refit = report.refits[index];
        digest.signed_field(indexed_field("refits", index, "date"),
                            refit.date);
        digest.double_field(indexed_field("refits", index, "forecast"),
                            refit.forecast);
        digest.double_field(indexed_field("refits", index, "mean"),
                            refit.mean);
        digest.double_field(
            indexed_field("refits", index, "standard_deviation"),
            refit.standard_deviation);
        digest.size_field(indexed_field("refits", index, "n_observations"),
                          refit.n_observations);
    }
    digest.string_field("diagnostics.method", report.diagnostics.method);
    digest.string_field("diagnostics.quantile_method",
                        report.diagnostics.quantile_method);
    digest.size_field("diagnostics.window", report.diagnostics.window);
    digest.size_field("diagnostics.refit_cadence",
                      report.diagnostics.refit_cadence);
    digest.size_field("diagnostics.forecast_count",
                      report.diagnostics.forecast_count);
    digest.string_field("diagnostics.backtest_status",
                        report.diagnostics.backtest_status);
    digest.string_field("diagnostics.reason", report.diagnostics.reason);
    digest.size_field("diagnostics.n_observations",
                      report.diagnostics.n_observations);
    digest.bool_field("has_backtest", report.has_backtest);
    append_risk_backtest(digest, "backtest", report.backtest);
    digest.string_field("traffic_light_zone", report.traffic_light_zone);
    digest.optional_string_field("timestamp_index_name",
                                 report.timestamp_index_name);
    digest.optional_string_field("timestamp_timezone",
                                 report.timestamp_timezone);
    digest.string_field("disclosure", report.disclosure);
    digest.signed_field("schema_version", report.schema_version);
}

void append_portfolio_transactions(
    typed_digest_builder& digest,
    const std::vector<portfolio_transaction>& transactions) {
    digest.size_field("transactions.size", transactions.size());
    for (std::size_t index = 0U; index < transactions.size(); ++index) {
        const auto& transaction = transactions[index];
        digest.signed_field(indexed_field("transactions", index, "date"),
                            transaction.date);
        digest.string_field(indexed_field("transactions", index, "symbol"),
                            transaction.symbol);
        digest.double_field(indexed_field("transactions", index, "amount"),
                            transaction.amount);
        digest.double_field(indexed_field("transactions", index, "price"),
                            transaction.price);
    }
}

template <typename T>
void append_dataframe_column(const dataframe& frame, const std::string& name,
                             const std::string& prefix,
                             const std::string_view type_name,
                             typed_digest_builder& digest) {
    digest.string_field(prefix + ".type", type_name);
    const auto& values = frame.get_column<T>(name.c_str());
    digest.size_field(prefix + ".values.size", values.size());
    for (std::size_t index = 0U; index < values.size(); ++index) {
        const auto field = indexed_field(prefix + ".values", index, "value");
        if constexpr (std::is_same_v<T, bool>) {
            digest.bool_field(field, static_cast<bool>(values[index]));
        } else if constexpr (std::is_same_v<T, float>) {
            digest.float_field(field, values[index]);
        } else if constexpr (std::is_same_v<T, double>) {
            digest.double_field(field, values[index]);
        } else if constexpr (std::is_integral_v<T> && std::is_signed_v<T>) {
            digest.signed_field(field,
                                static_cast<std::int64_t>(values[index]));
        } else if constexpr (std::is_integral_v<T> &&
                             std::is_unsigned_v<T>) {
            digest.unsigned_field(field,
                                  static_cast<std::uint64_t>(values[index]));
        } else if constexpr (std::is_same_v<T, std::string>) {
            digest.string_field(field, values[index]);
        }
    }
}

bool append_supported_dataframe_column(const dataframe& frame,
                                       const std::string& name,
                                       const std::string& prefix,
                                       const std::type_index type,
                                       typed_digest_builder& digest) {
#define FINCORE_RUNTIME_APPEND_COLUMN(Type, Label)                            \
    if (type == std::type_index(typeid(Type))) {                              \
        append_dataframe_column<Type>(frame, name, prefix, Label, digest);    \
        return true;                                                          \
    }
    FINCORE_RUNTIME_APPEND_COLUMN(bool, "bool")
    FINCORE_RUNTIME_APPEND_COLUMN(char, "char")
    FINCORE_RUNTIME_APPEND_COLUMN(signed char, "signed_char")
    FINCORE_RUNTIME_APPEND_COLUMN(unsigned char, "unsigned_char")
    FINCORE_RUNTIME_APPEND_COLUMN(short, "short")
    FINCORE_RUNTIME_APPEND_COLUMN(unsigned short, "unsigned_short")
    FINCORE_RUNTIME_APPEND_COLUMN(int, "int")
    FINCORE_RUNTIME_APPEND_COLUMN(unsigned int, "unsigned_int")
    FINCORE_RUNTIME_APPEND_COLUMN(long, "long")
    FINCORE_RUNTIME_APPEND_COLUMN(unsigned long, "unsigned_long")
    FINCORE_RUNTIME_APPEND_COLUMN(long long, "long_long")
    FINCORE_RUNTIME_APPEND_COLUMN(unsigned long long, "unsigned_long_long")
    FINCORE_RUNTIME_APPEND_COLUMN(float, "float")
    FINCORE_RUNTIME_APPEND_COLUMN(double, "double")
    FINCORE_RUNTIME_APPEND_COLUMN(std::string, "string")
#undef FINCORE_RUNTIME_APPEND_COLUMN
    return false;
}


}  // namespace

namespace runtime_internal {

std::string canonical_operation(const operation_spec& spec) {
    typed_digest_builder digest{"operation_spec"};
    digest.string_field("operation_id", spec.operation_id);
    digest.string_field("capability_id", spec.capability_id);
    digest.string_field("domain", spec.domain);
    digest.bool_field("deterministic", spec.deterministic);
    digest.string_field("rng_policy", spec.rng_policy);
    digest.optional_string_field("semantic_mode", spec.semantic_mode);
    digest.optional_string_field("mode_approval", spec.mode_approval);
    digest.size_field("provenance.size", spec.provenance.size());
    std::size_t index = 0U;
    for (const auto& entry : spec.provenance) {
        const auto prefix =
            "provenance[" + std::to_string(index++) + "]";
        digest.string_field(prefix + ".key", entry.first);
        digest.string_field(prefix + ".value", entry.second);
    }
    return digest.finish();
}


}  // namespace runtime_internal

std::string runtime_value_digest(const runtime_value& value) {
    typed_digest_builder digest{"runtime_value"};
    if (std::holds_alternative<std::monostate>(value.data)) {
        digest.string_field("value_type", "null");
    } else if (const auto* bool_item = std::get_if<bool>(&value.data)) {
        digest.string_field("value_type", "bool");
        digest.bool_field("value", *bool_item);
    } else if (const auto* int_item = std::get_if<std::int64_t>(&value.data)) {
        digest.string_field("value_type", "int64");
        digest.signed_field("value", *int_item);
    } else if (const auto* dbl_item = std::get_if<double>(&value.data)) {
        digest.string_field("value_type", "double");
        digest.double_field("value", *dbl_item);
    } else if (const auto* str_item = std::get_if<std::string>(&value.data)) {
        digest.string_field("value_type", "string");
        digest.string_field("value", *str_item);
    } else if (const auto* frame = std::get_if<dataframe>(&value.data)) {
        digest.string_field("value_type", "dataframe");
        digest.size_field("index.size", frame->get_index().size());
        const auto columns = frame->get_columns_info<
            bool, char, signed char, unsigned char, short, unsigned short,
            int, unsigned int, long, unsigned long, long long,
            unsigned long long, float, double, std::string>();
        if (columns.size() != frame->shape().second) {
            throw input_error{
                "unsupported runtime dataframe column type"};
        }
        digest.size_field("columns.size", columns.size());
        for (std::size_t column_index = 0U; column_index < columns.size();
             ++column_index) {
            const auto& info = columns[column_index];
            const std::string name{std::get<0>(info).c_str()};
            const std::string prefix = "columns[" +
                                       std::to_string(column_index) + "]";
            digest.string_field(prefix + ".name", name);
            digest.size_field(prefix + ".values.size", std::get<1>(info));
            if (!append_supported_dataframe_column(
                    *frame, name, prefix, std::get<2>(info), digest)) {
                throw input_error{
                    "unsupported runtime dataframe column type: " + name};
            }
        }
        const auto& index = frame->get_index();
        for (std::size_t position = 0U; position < index.size(); ++position) {
            digest.signed_field(indexed_field("index", position, "timestamp"),
                                index[position]);
        }
    } else if (const auto* document =
                   std::get_if<report_document>(&value.data)) {
        digest.string_field("value_type", "report_document");
        digest.string_field("value", document->to_json());
    } else if (const auto* spec =
                   std::get_if<risk_model_spec>(&value.data)) {
        digest.string_field("value_type", "risk_model_spec");
        append_risk_model_spec(digest, "value", *spec);
    } else if (const auto* result =
                   std::get_if<walk_forward_var_result>(&value.data)) {
        digest.string_field("value_type", "walk_forward_var_result");
        append_walk_forward_result(digest, *result);
    } else if (const auto* report =
                   std::get_if<risk_validation_report>(&value.data)) {
        digest.string_field("value_type", "risk_validation_report");
        append_risk_validation_report(digest, *report);
    } else if (const auto* transactions =
                   std::get_if<std::vector<portfolio_transaction>>(
                       &value.data)) {
        digest.string_field("value_type", "portfolio_transactions");
        append_portfolio_transactions(digest, *transactions);
    }
    return digest.finish();
}

std::string operation_spec::implementation_fingerprint() const {
    const auto symbol = provenance.find("kernel_symbol");
    if (symbol != provenance.end() && !symbol->second.empty()) {
        return symbol->second;
    }
    return domain + ":" + capability_id;
}

operations_provider make_operations_provider(
    std::vector<operation_spec> declarations) {
    return [declarations = std::move(declarations)]() {
        return declarations;
    };
}


}  // namespace fincore
