#include <fincore/factor/serialization.hpp>

#include <fincore/detail/digest.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/data/snapshots.hpp>
#include <fincore/error.hpp>
#include <fincore/factor/research.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fincore {
namespace {

constexpr const char* factor_serialization_schema =
    "fincore-factor-analysis-native-v1";

factor_value::array_type number_array(const std::vector<timestamp>& values) {
    factor_value::array_type result;
    result.reserve(values.size());
    for (const timestamp value : values) {
        result.emplace_back(value);
    }
    return result;
}

factor_value::array_type string_array(const std::vector<std::string>& values) {
    factor_value::array_type result;
    result.reserve(values.size());
    for (const std::string& value : values) {
        result.emplace_back(value);
    }
    return result;
}

factor_value::array_type int_array(const std::vector<int>& values) {
    factor_value::array_type result;
    result.reserve(values.size());
    for (const int value : values) {
        result.emplace_back(static_cast<std::int64_t>(value));
    }
    return result;
}

template <typename Value>
factor_value::array_type double_array(const std::vector<Value>& values) {
    factor_value::array_type result;
    result.reserve(values.size());
    for (const double value : values) {
        if (std::isfinite(value)) {
            result.emplace_back(value);
        } else {
            result.emplace_back();
        }
    }
    return result;
}

factor_value config_value(const factor_analysis_config& config) {
    factor_value::object_type object;
    object["long_short"] = config.long_short;
    object["group_neutral"] = config.group_neutral;
    object["equal_weight"] = config.equal_weight;
    object["by_group"] = config.by_group;
    object["periods"] = string_array(config.periods);
    object["turnover_periods"] = int_array(config.turnover_periods);
    object["time_aggregation"] = string_array(config.time_aggregation);
    object["include_portfolio_inputs"] = config.include_portfolio_inputs;
    object["portfolio_benchmark_period"] = config.portfolio_benchmark_period;
    return factor_value{std::move(object)};
}

factor_value ic_table_value(const factor_ic_table& table) {
    factor_value::object_type object;
    object["dates"] = number_array(table.dates);
    object["labels"] = string_array(table.labels);
    object["values"] = double_array(table.values);
    object["groups"] = string_array(table.groups);
    return factor_value{std::move(object)};
}

factor_value ic_summary_value(const factor_ic_summary& summary) {
    factor_value::object_type object;
    object["labels"] = string_array(summary.labels);
    object["means"] = double_array(summary.means);
    object["groups"] = string_array(summary.groups);
    return factor_value{std::move(object)};
}

factor_value quantile_table_value(const quantile_return_table& table) {
    factor_value::object_type object;
    object["quantiles"] = int_array(table.quantiles);
    object["labels"] = string_array(table.labels);
    object["means"] = double_array(table.means);
    object["standard_errors"] = double_array(table.standard_errors);
    object["groups"] = string_array(table.groups);
    return factor_value{std::move(object)};
}

factor_value spread_value(const std::vector<factor_spread_row>& spreads) {
    factor_value::array_type rows;
    rows.reserve(spreads.size());
    for (const factor_spread_row& spread : spreads) {
        factor_value::object_type row;
        row["period"] = spread.period;
        row["spread"] = spread.spread;
        row["standard_error"] = spread.standard_error;
        row["group"] = spread.group;
        rows.emplace_back(std::move(row));
    }
    return factor_value{std::move(rows)};
}

factor_value quantile_statistics_value(
    const std::vector<factor_quantile_statistics>& statistics) {
    factor_value::array_type rows;
    rows.reserve(statistics.size());
    for (const factor_quantile_statistics& item : statistics) {
        factor_value::object_type row;
        row["quantile"] = static_cast<std::int64_t>(item.quantile);
        row["minimum"] = item.minimum;
        row["maximum"] = item.maximum;
        row["mean"] = item.mean;
        row["stddev"] = item.stddev;
        row["count"] = static_cast<std::int64_t>(item.count);
        row["count_percent"] = item.count_percent;
        rows.emplace_back(std::move(row));
    }
    return factor_value{std::move(rows)};
}

[[maybe_unused]] factor_value turnover_value(const std::vector<factor_turnover_series>& series) {
    factor_value::array_type rows;
    rows.reserve(series.size());
    for (const factor_turnover_series& item : series) {
        factor_value::object_type row;
        row["quantile"] = static_cast<std::int64_t>(item.quantile);
        row["lag"] = static_cast<std::int64_t>(item.lag);
        row["dates"] = number_array(item.values.dates);
        row["values"] = double_array(item.values.values);
        rows.emplace_back(std::move(row));
    }
    return factor_value{std::move(rows)};
}

factor_value loss_report_value(const factor_loss_report& report) {
    factor_value::object_type object;
    object["input_count"] = static_cast<std::int64_t>(report.input_count);
    object["finite_factor_count"] =
        static_cast<std::int64_t>(report.finite_factor_count);
    object["forward_returns_count"] =
        static_cast<std::int64_t>(report.forward_returns_count);
    object["binning_count"] = static_cast<std::int64_t>(report.binning_count);
    object["factor_input_loss"] = report.factor_input_loss;
    object["forward_returns_loss"] = report.forward_returns_loss;
    object["binning_loss"] = report.binning_loss;
    object["total_loss"] = report.total_loss;
    return factor_value{std::move(object)};
}

const factor_value& require_key(const factor_value& object,
                                const std::string_view key) {
    const factor_value* value = object.find(key);
    if (value == nullptr) {
        throw input_error{"serialized factor model is missing: " +
                          std::string(key)};
    }
    return *value;
}

std::int64_t read_integer(const factor_value& value) {
    if (value.is_integer()) {
        return value.as_integer();
    }
    throw input_error{"serialized factor model expected an integer"};
}

std::size_t read_non_negative_size(const factor_value& value) {
    const std::int64_t raw = read_integer(value);
    if (raw < 0 || static_cast<std::uint64_t>(raw) >
                       static_cast<std::uint64_t>(
                           std::numeric_limits<std::size_t>::max())) {
        throw input_error{"serialized factor model expected a non-negative count"};
    }
    return static_cast<std::size_t>(raw);
}

int read_bounded_int(const factor_value& value) {
    const std::int64_t raw = read_integer(value);
    if (raw < std::numeric_limits<int>::min() ||
        raw > std::numeric_limits<int>::max()) {
        throw input_error{"serialized factor model integer is out of range"};
    }
    return static_cast<int>(raw);
}

double read_number(const factor_value& value) {
    if (value.is_number()) {
        return value.as_number();
    }
    if (value.is_integer()) {
        return static_cast<double>(value.as_integer());
    }
    throw input_error{"serialized factor model expected a number"};
}

std::string read_string(const factor_value& value) {
    if (value.is_string()) {
        return value.as_string();
    }
    throw input_error{"serialized factor model expected a string"};
}

std::vector<std::string> read_strings(const factor_value& value) {
    if (!value.is_array()) {
        throw input_error{"serialized factor model expected a string array"};
    }
    std::vector<std::string> result;
    for (const factor_value& item : value.as_array()) {
        result.push_back(read_string(item));
    }
    return result;
}

std::vector<int> read_integers(const factor_value& value) {
    if (!value.is_array()) {
        throw input_error{"serialized factor model expected an integer array"};
    }
    std::vector<int> result;
    for (const factor_value& item : value.as_array()) {
        result.push_back(read_bounded_int(item));
    }
    return result;
}

bool read_bool(const factor_value& value) {
    if (value.is_bool()) {
        return value.as_bool();
    }
    throw input_error{"serialized factor model expected a boolean"};
}

factor_analysis_config read_config(const factor_value& value) {
    factor_analysis_config config;
    config.long_short = read_bool(require_key(value, "long_short"));
    config.group_neutral = read_bool(require_key(value, "group_neutral"));
    config.equal_weight = read_bool(require_key(value, "equal_weight"));
    config.by_group = read_bool(require_key(value, "by_group"));
    config.periods = read_strings(require_key(value, "periods"));
    config.turnover_periods = read_integers(require_key(value, "turnover_periods"));
    config.time_aggregation =
        read_strings(require_key(value, "time_aggregation"));
    config.include_portfolio_inputs =
        read_bool(require_key(value, "include_portfolio_inputs"));
    config.portfolio_benchmark_period =
        read_string(require_key(value, "portfolio_benchmark_period"));
    return config;
}

factor_loss_report read_loss_report(const factor_value& value) {
    factor_loss_report report;
    report.input_count = read_non_negative_size(require_key(value, "input_count"));
    report.finite_factor_count =
        read_non_negative_size(require_key(value, "finite_factor_count"));
    report.forward_returns_count =
        read_non_negative_size(require_key(value, "forward_returns_count"));
    report.binning_count =
        read_non_negative_size(require_key(value, "binning_count"));
    report.factor_input_loss =
        read_number(require_key(value, "factor_input_loss"));
    report.forward_returns_loss =
        read_number(require_key(value, "forward_returns_loss"));
    report.binning_loss = read_number(require_key(value, "binning_loss"));
    report.total_loss = read_number(require_key(value, "total_loss"));
    return report;
}

// --- Strict JSON parser ---------------------------------------------------

class json_parser {
public:
    explicit json_parser(const std::string_view text) : text_(text) {}

    factor_value parse() {
        skip_whitespace();
        factor_value value = parse_value(0U);
        skip_whitespace();
        if (position_ != text_.size()) {
            throw input_error{"unexpected trailing JSON content"};
        }
        return value;
    }

private:
    static constexpr std::size_t maximum_depth = 128U;

    factor_value parse_value(const std::size_t depth) {
        if (depth > maximum_depth) {
            throw input_error{"excessive JSON nesting depth"};
        }
        if (position_ >= text_.size()) {
            throw input_error{"unexpected end of JSON input"};
        }
        const char character = text_[position_];
        switch (character) {
            case '{':
                return parse_object(depth + 1U);
            case '[':
                return parse_array(depth + 1U);
            case '"':
                return factor_value{parse_string()};
            case 't':
                expect_literal("true");
                return factor_value{true};
            case 'f':
                expect_literal("false");
                return factor_value{false};
            case 'n':
                expect_literal("null");
                return factor_value{};
            default:
                return parse_number();
        }
    }

    factor_value parse_object(const std::size_t depth) {
        ++position_;
        factor_value::object_type object;
        skip_whitespace();
        if (position_ < text_.size() && text_[position_] == '}') {
            ++position_;
            return factor_value{std::move(object)};
        }
        while (true) {
            skip_whitespace();
            if (position_ >= text_.size() || text_[position_] != '"') {
                throw input_error{"JSON object keys must be strings"};
            }
            std::string key = parse_string();
            skip_whitespace();
            if (position_ >= text_.size() || text_[position_] != ':') {
                throw input_error{"JSON object expected ':'"};
            }
            ++position_;
            skip_whitespace();
            object.emplace(std::move(key), parse_value(depth));
            skip_whitespace();
            if (position_ >= text_.size()) {
                throw input_error{"unterminated JSON object"};
            }
            if (text_[position_] == ',') {
                ++position_;
                continue;
            }
            if (text_[position_] == '}') {
                ++position_;
                return factor_value{std::move(object)};
            }
            throw input_error{"JSON object expected ',' or '}'"};
        }
    }

    factor_value parse_array(const std::size_t depth) {
        ++position_;
        factor_value::array_type array;
        skip_whitespace();
        if (position_ < text_.size() && text_[position_] == ']') {
            ++position_;
            return factor_value{std::move(array)};
        }
        while (true) {
            skip_whitespace();
            array.push_back(parse_value(depth));
            skip_whitespace();
            if (position_ >= text_.size()) {
                throw input_error{"unterminated JSON array"};
            }
            if (text_[position_] == ',') {
                ++position_;
                continue;
            }
            if (text_[position_] == ']') {
                ++position_;
                return factor_value{std::move(array)};
            }
            throw input_error{"JSON array expected ',' or ']'"};
        }
    }

    static void append_utf8(std::string& output, std::uint32_t code_point) {
        if (code_point <= 0x7FU) {
            output.push_back(static_cast<char>(code_point));
        } else if (code_point <= 0x7FFU) {
            output.push_back(static_cast<char>(0xC0U | (code_point >> 6U)));
            output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
        } else if (code_point <= 0xFFFFU) {
            output.push_back(static_cast<char>(0xE0U | (code_point >> 12U)));
            output.push_back(
                static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
            output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
        } else {
            output.push_back(static_cast<char>(0xF0U | (code_point >> 18U)));
            output.push_back(
                static_cast<char>(0x80U | ((code_point >> 12U) & 0x3FU)));
            output.push_back(
                static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
            output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
        }
    }

    std::uint32_t parse_hex_unit() {
        if (position_ + 4U > text_.size()) {
            throw input_error{"truncated JSON unicode escape"};
        }
        std::uint32_t value = 0U;
        for (int index = 0; index < 4; ++index) {
            const char character = text_[position_++];
            value <<= 4U;
            if (character >= '0' && character <= '9') {
                value |= static_cast<std::uint32_t>(character - '0');
            } else if (character >= 'a' && character <= 'f') {
                value |= static_cast<std::uint32_t>(character - 'a' + 10);
            } else if (character >= 'A' && character <= 'F') {
                value |= static_cast<std::uint32_t>(character - 'A' + 10);
            } else {
                throw input_error{"invalid JSON unicode escape"};
            }
        }
        return value;
    }

    std::string parse_string() {
        ++position_;
        std::string result;
        while (position_ < text_.size()) {
            const auto raw = static_cast<unsigned char>(text_[position_++]);
            if (raw == '"') {
                detail::validate_utf8_strict(
                    result, "JSON string must be valid UTF-8");
                return result;
            }
            if (raw < 0x20U) {
                throw input_error{"unescaped JSON control character"};
            }
            if (raw != '\\') {
                result.push_back(static_cast<char>(raw));
                continue;
            }
            if (position_ >= text_.size()) {
                throw input_error{"unterminated JSON escape"};
            }
            const char escape = text_[position_++];
            switch (escape) {
                case '"':
                case '\\':
                case '/':
                    result.push_back(escape);
                    break;
                case 'b':
                    result.push_back('\b');
                    break;
                case 'f':
                    result.push_back('\f');
                    break;
                case 'n':
                    result.push_back('\n');
                    break;
                case 'r':
                    result.push_back('\r');
                    break;
                case 't':
                    result.push_back('\t');
                    break;
                case 'u': {
                    std::uint32_t code_point = parse_hex_unit();
                    if (code_point >= 0xD800U && code_point <= 0xDBFFU) {
                        if (position_ + 2U > text_.size() ||
                            text_[position_] != '\\' ||
                            text_[position_ + 1U] != 'u') {
                            throw input_error{"invalid JSON surrogate pair"};
                        }
                        position_ += 2U;
                        const std::uint32_t low = parse_hex_unit();
                        if (low < 0xDC00U || low > 0xDFFFU) {
                            throw input_error{"invalid JSON surrogate pair"};
                        }
                        code_point =
                            0x10000U + ((code_point - 0xD800U) << 10U) +
                            (low - 0xDC00U);
                    } else if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
                        throw input_error{"invalid JSON surrogate pair"};
                    }
                    append_utf8(result, code_point);
                    break;
                }
                default:
                    throw input_error{"invalid JSON escape"};
            }
        }
        throw input_error{"unterminated JSON string"};
    }

    factor_value parse_number() {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') {
            ++position_;
        }
        while (position_ < text_.size() &&
               text_[position_] >= '0' && text_[position_] <= '9') {
            ++position_;
        }
        bool floating = false;
        if (position_ < text_.size() && text_[position_] == '.') {
            floating = true;
            ++position_;
            while (position_ < text_.size() &&
                   text_[position_] >= '0' && text_[position_] <= '9') {
                ++position_;
            }
        }
        if (position_ < text_.size() &&
            (text_[position_] == 'e' || text_[position_] == 'E')) {
            floating = true;
            ++position_;
            if (position_ < text_.size() &&
                (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            while (position_ < text_.size() &&
                   text_[position_] >= '0' && text_[position_] <= '9') {
                ++position_;
            }
        }
        if (position_ == start ||
            (position_ == start + 1U && text_[start] == '-')) {
            throw input_error{"invalid JSON number"};
        }
        const std::string_view token = text_.substr(start, position_ - start);
        if (!floating) {
            std::int64_t integer = 0;
            const auto [pointer, error] =
                std::from_chars(token.data(), token.data() + token.size(),
                                integer);
            if (error == std::errc{} && pointer == token.data() + token.size()) {
                return factor_value{integer};
            }
        }
        double number = 0.0;
        const auto [pointer, error] =
            std::from_chars(token.data(), token.data() + token.size(), number);
        if (error != std::errc{} || pointer != token.data() + token.size() ||
            !std::isfinite(number)) {
            throw input_error{"invalid JSON number"};
        }
        return factor_value{number};
    }

    void expect_literal(const std::string_view literal) {
        if (text_.substr(position_, literal.size()) != literal) {
            throw input_error{"invalid JSON literal"};
        }
        position_ += literal.size();
    }

    void skip_whitespace() {
        while (position_ < text_.size()) {
            const char character = text_[position_];
            if (character != ' ' && character != '\t' && character != '\n' &&
                character != '\r') {
                return;
            }
            ++position_;
        }
    }

    std::string_view text_;
    std::size_t position_ = 0U;
};

void append_big_endian(std::string& output, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        output.push_back(static_cast<char>((value >> shift) & 0xFFU));
    }
}

}  // namespace

const factor_value& factor_value::at(const std::string_view key) const {
    const factor_value* value = find(key);
    if (value == nullptr) {
        throw input_error{"factor value has no key: " + std::string(key)};
    }
    return *value;
}

const factor_value* factor_value::find(const std::string_view key) const noexcept {
    if (!is_object()) {
        return nullptr;
    }
    const object_type& object = as_object();
    const auto found = object.find(std::string(key));
    return found == object.end() ? nullptr : &found->second;
}

std::string to_json_string(const factor_value& value) {
    std::string output;
    detail::json_writer writer(output);
    const auto write = [&writer](const factor_value& item,
                                 const std::size_t depth,
                                 const auto& self) -> void {
        if (depth > 128U) {
            throw input_error{"excessive JSON nesting depth"};
        }
        if (item.is_null()) {
            writer.value_null();
        } else if (item.is_bool()) {
            writer.value_boolean(item.as_bool());
        } else if (item.is_integer()) {
            writer.value_integer(item.as_integer());
        } else if (item.is_number()) {
            writer.value_number(item.as_number(), "factor value");
        } else if (item.is_string()) {
            writer.value_string(item.as_string());
        } else if (item.is_array()) {
            writer.begin_array();
            for (const factor_value& entry : item.as_array()) {
                self(entry, depth + 1U, self);
            }
            writer.end_array();
        } else {
            writer.begin_object();
            for (const auto& [key, entry] : item.as_object()) {
                writer.key(key);
                self(entry, depth + 1U, self);
            }
            writer.end_object();
        }
    };
    write(value, 0U, write);
    return output;
}

factor_value parse_json_value(const std::string_view text) {
    return json_parser(text).parse();
}

factor_value serializable_value(const factor_analysis_model& model) {
    factor_value::object_type object;
    object["schema"] = factor_serialization_schema;
    object["fingerprint_version"] =
        static_cast<std::int64_t>(model.result_fingerprint_version);
    object["result_fingerprint"] = model.result_fingerprint;
    object["config"] = config_value(model.config);
    object["forward_periods"] = string_array(model.forward_periods);
    object["loss_report"] = loss_report_value(model.factor_data.loss_report);
    object["quantile_statistics"] =
        quantile_statistics_value(model.quantile_statistics);
    object["information_coefficient"] =
        ic_table_value(model.information_coefficient);
    object["mean_information_coefficient"] =
        ic_summary_value(model.mean_information_coefficient);
    object["mean_returns_by_quantile"] =
        quantile_table_value(model.mean_returns_by_quantile);
    object["mean_return_spread"] = spread_value(model.mean_return_spread);
    factor_value::array_type ranks;
    ranks.reserve(model.rank_autocorrelation.size());
    for (const factor_rank_autocorrelation_series& item :
         model.rank_autocorrelation) {
        factor_value::object_type row;
        row["lag"] = static_cast<std::int64_t>(item.lag);
        row["dates"] = number_array(item.values.dates);
        row["values"] = double_array(item.values.values);
        ranks.emplace_back(std::move(row));
    }
    object["factor_rank_autocorrelation"] = factor_value{std::move(ranks)};
    factor_value::array_type turnover;
    turnover.reserve(model.quantile_turnover.size());
    for (const factor_turnover_series& item : model.quantile_turnover) {
        factor_value::object_type row;
        row["quantile"] = static_cast<std::int64_t>(item.quantile);
        row["lag"] = static_cast<std::int64_t>(item.lag);
        row["dates"] = number_array(item.values.dates);
        row["values"] = double_array(item.values.values);
        turnover.emplace_back(std::move(row));
    }
    object["quantile_turnover"] = factor_value{std::move(turnover)};
    if (model.event_analysis.has_value()) {
        const factor_event_model& event = *model.event_analysis;
        factor_value::object_type event_object;
        event_object["offsets"] = int_array(event.offsets);
        event_object["event_dates"] = number_array(event.event_dates);
        event_object["mean_returns"] = double_array(event.mean_returns);
        event_object["return_distribution"] =
            double_array(event.return_distribution);
        object["event_analysis"] = factor_value{std::move(event_object)};
    } else {
        object["event_analysis"] = factor_value{};
    }
    return factor_value{std::move(object)};
}

factor_value serializable_value(const factor_loss_report& report) {
    return loss_report_value(report);
}

std::string to_serializable(const factor_analysis_model& model) {
    return to_json_string(serializable_value(model));
}

std::string factor_analysis_model::to_serializable() const {
    return fincore::to_serializable(*this);
}

factor_value deserialize_serializable_value(const std::string_view text) {
    return parse_json_value(text);
}

factor_model_envelope deserialize_factor_model(const std::string_view text) {
    const factor_value root = parse_json_value(text);
    if (!root.is_object()) {
        throw input_error{"serialized factor model must be an object"};
    }
    factor_model_envelope envelope;
    envelope.schema = read_string(require_key(root, "schema"));
    if (envelope.schema != factor_serialization_schema) {
        throw input_error{"unsupported factor model serialization schema"};
    }
    const std::int64_t version =
        read_integer(require_key(root, "fingerprint_version"));
    if (version < 0 || version > std::numeric_limits<std::uint32_t>::max()) {
        throw input_error{"invalid factor model fingerprint version"};
    }
    envelope.fingerprint_version = static_cast<std::uint32_t>(version);
    envelope.result_fingerprint =
        read_string(require_key(root, "result_fingerprint"));
    envelope.config = read_config(require_key(root, "config"));
    envelope.forward_periods =
        read_strings(require_key(root, "forward_periods"));
    envelope.loss_report = read_loss_report(require_key(root, "loss_report"));
    return envelope;
}

std::string detail::canonical_factor_value(const factor_value& value) {
    std::string output;
    output.reserve(256U);
    const auto encode = [&output](const factor_value& item,
                                  const std::size_t depth,
                                  const auto& self) -> void {
        if (depth > 128U) {
            throw input_error{"excessive factor value nesting depth"};
        }
        if (item.is_null()) {
            output += "N";
            return;
        }
        if (item.is_bool()) {
            output += item.as_bool() ? "B1" : "B0";
            return;
        }
        if (item.is_integer()) {
            output += "I";
            append_big_endian(output,
                              static_cast<std::uint64_t>(item.as_integer()));
            return;
        }
        if (item.is_number()) {
            output += "D";
            double number = item.as_number();
            // Quiet-NaN normalization keeps signalling NaN payloads and the
            // platform-specific NaN bits out of the fingerprint.
            if (std::isnan(number)) {
                number = std::numeric_limits<double>::quiet_NaN();
            }
            std::uint64_t bits = 0U;
            std::memcpy(&bits, &number, sizeof(bits));
            append_big_endian(output, bits);
            return;
        }
        if (item.is_string()) {
            const std::string& text = item.as_string();
            output += "S";
            append_big_endian(output, text.size());
            output += text;
            return;
        }
        if (item.is_array()) {
            output += "A";
            append_big_endian(output, item.as_array().size());
            for (const factor_value& entry : item.as_array()) {
                self(entry, depth + 1U, self);
            }
            return;
        }
        output += "O";
        append_big_endian(output, item.as_object().size());
        // factor_value objects are ordered containers, so the emitted key order
        // is fixed and independent of the order entries were inserted in.
        for (const auto& [key, entry] : item.as_object()) {
            append_big_endian(output, key.size());
            output += key;
            self(entry, depth + 1U, self);
        }
    };
    // Tagged so a future encoding change cannot silently collide with an
    // existing fingerprint.
    output += "fincore-factor-value-v1";
    encode(value, 0U, encode);
    return output;
}

std::string fingerprint_value(const factor_value& value) {
    const std::string canonical = detail::canonical_factor_value(value);
    return detail::sha256_hex(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(canonical.data()),
        canonical.size()));
}

std::string fingerprint_value(const factor_analysis_model& model) {
    return fingerprint_value(serializable_value(model));
}

std::string fingerprint_value(const factor_loss_report& report) {
    return fingerprint_value(serializable_value(report));
}

dataframe_snapshot::dataframe_snapshot(dataframe value)
    : data_(std::move(value)), content_sha256_(dataframe_content_sha256(data_)) {}

dataframe_snapshot snapshot_pandas(const dataframe& value) {
    // StdDataFrame copies own their storage, so this is a recursive native
    // snapshot equivalent to the pinned pandas pickle round-trip.
    return dataframe_snapshot{value};
}

dataframe_snapshot snapshot_pandas(dataframe&& value) {
    return dataframe_snapshot{std::move(value)};
}


}  // namespace fincore
