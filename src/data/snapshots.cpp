#include <fincore/data/snapshots.hpp>

#include <fincore/detail/digest.hpp>
#include <fincore/detail/json.hpp>
#include <fincore/errors.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <variant>
#include <vector>

namespace fincore {
namespace {

class buffered_sha256_sink {
 public:
  void push_back(const char ch) {
    if (used_ == buffer_.size()) {
      flush();
    }
    buffer_[used_++] = static_cast<std::uint8_t>(ch);
  }

  void append(const char* data, const std::size_t length) {
    std::size_t offset = 0U;
    while (offset < length) {
      if (used_ == buffer_.size()) {
        flush();
      }
      const std::size_t space = buffer_.size() - used_;
      const std::size_t chunk = std::min(space, length - offset);
      std::memcpy(buffer_.data() + used_, data + offset, chunk);
      used_ += chunk;
      offset += chunk;
    }
  }

  void append(const std::size_t count, const char ch) {
    for (std::size_t i = 0U; i < count; ++i) {
      push_back(ch);
    }
  }

  buffered_sha256_sink& operator+=(const std::string_view text) {
    append(text.data(), text.size());
    return *this;
  }

  [[nodiscard]] std::string finish_hex() {
    flush();
    return hasher_.finish_hex();
  }

 private:
  void flush() {
    if (used_ != 0U) {
      hasher_.update(std::span<const std::uint8_t>(buffer_.data(), used_));
      used_ = 0U;
    }
  }

  detail::sha256_hasher hasher_{};
  std::array<std::uint8_t, 16384U> buffer_{};
  std::size_t used_ = 0U;
};

template <typename Sink>
void csv_append_escaped(Sink& sink, const std::string_view text) {
  if (text.find_first_of(",\"\n\r") == std::string_view::npos) {
    sink.append(text.data(), text.size());
    return;
  }
  sink.push_back('"');
  std::size_t run_start = 0U;
  for (std::size_t i = 0U; i < text.size(); ++i) {
    if (text[i] == '"') {
      if (i > run_start) {
        sink.append(text.data() + run_start, i - run_start);
      }
      sink.append("\"\"", 2U);
      run_start = i + 1U;
    }
  }
  if (text.size() > run_start) {
    sink.append(text.data() + run_start, text.size() - run_start);
  }
  sink.push_back('"');
}

template <typename Sink>
void append_float_field(Sink& sink, const double value) {
  if (std::isnan(value)) {
    return;
  }
  if (std::isinf(value)) {
    if (value < 0.0) {
      sink.append("-inf", 4U);
    } else {
      sink.append("inf", 3U);
    }
    return;
  }
  detail::append_python_float(sink, value, "data snapshot CSV");
}

template <typename T, typename Sink>
void append_integral_field(Sink& sink, const T value) {
  char buffer[32];
  if constexpr (std::is_signed_v<T>) {
    const auto conv = std::to_chars(
        buffer, buffer + sizeof(buffer), static_cast<std::int64_t>(value));
    sink.append(buffer, static_cast<std::size_t>(conv.ptr - buffer));
  } else {
    const auto conv = std::to_chars(
        buffer, buffer + sizeof(buffer), static_cast<std::uint64_t>(value));
    sink.append(buffer, static_cast<std::size_t>(conv.ptr - buffer));
  }
}

using column_ptr = std::variant<
    const std::vector<double>*, const std::vector<float>*,
    const std::vector<bool>*, const std::vector<std::string>*,
    const std::vector<char>*, const std::vector<signed char>*,
    const std::vector<unsigned char>*, const std::vector<short>*,
    const std::vector<unsigned short>*, const std::vector<int>*,
    const std::vector<unsigned int>*, const std::vector<long>*,
    const std::vector<unsigned long>*, const std::vector<long long>*,
    const std::vector<unsigned long long>*>;

column_ptr resolve_column(const dataframe& frame, const std::string& name,
                          const std::type_index type) {
  if (type == typeid(double)) {
    return &frame.get_column<double>(name.c_str());
  }
  if (type == typeid(float)) {
    return &frame.get_column<float>(name.c_str());
  }
  if (type == typeid(bool)) {
    return &frame.get_column<bool>(name.c_str());
  }
  if (type == typeid(std::string)) {
    return &frame.get_column<std::string>(name.c_str());
  }
  if (type == typeid(char)) {
    return &frame.get_column<char>(name.c_str());
  }
  if (type == typeid(signed char)) {
    return &frame.get_column<signed char>(name.c_str());
  }
  if (type == typeid(unsigned char)) {
    return &frame.get_column<unsigned char>(name.c_str());
  }
  if (type == typeid(short)) {
    return &frame.get_column<short>(name.c_str());
  }
  if (type == typeid(unsigned short)) {
    return &frame.get_column<unsigned short>(name.c_str());
  }
  if (type == typeid(int)) {
    return &frame.get_column<int>(name.c_str());
  }
  if (type == typeid(unsigned int)) {
    return &frame.get_column<unsigned int>(name.c_str());
  }
  if (type == typeid(long)) {
    return &frame.get_column<long>(name.c_str());
  }
  if (type == typeid(unsigned long)) {
    return &frame.get_column<unsigned long>(name.c_str());
  }
  if (type == typeid(long long)) {
    return &frame.get_column<long long>(name.c_str());
  }
  if (type == typeid(unsigned long long)) {
    return &frame.get_column<unsigned long long>(name.c_str());
  }
  throw fincore_error{
      unsupported_format_error("unsupported dataframe column type", name)};
}

template <typename Sink>
void append_cell(Sink& sink, const column_ptr& col, const std::size_t row) {
  std::visit(
      [&sink, row](const auto* values) {
        using Vec = std::remove_cv_t<std::remove_pointer_t<decltype(values)>>;
        using Elem = typename Vec::value_type;
        if constexpr (std::is_same_v<Elem, double>) {
          append_float_field(sink, (*values)[row]);
        } else if constexpr (std::is_same_v<Elem, float>) {
          append_float_field(sink, static_cast<double>((*values)[row]));
        } else if constexpr (std::is_same_v<Elem, bool>) {
          if ((*values)[row]) {
            sink.append("True", 4U);
          } else {
            sink.append("False", 5U);
          }
        } else if constexpr (std::is_same_v<Elem, std::string>) {
          csv_append_escaped(sink, (*values)[row]);
        } else {
          append_integral_field(sink, (*values)[row]);
        }
      },
      col);
}

template <typename Sink>
void emit_dataframe_csv(const dataframe& frame, Sink& sink) {
  const auto columns = frame.get_columns_info<
      bool, char, signed char, unsigned char, short, unsigned short, int,
      unsigned int, long, unsigned long, long long, unsigned long long, float,
      double, std::string>();
  if (columns.size() != frame.shape().second) {
    throw fincore_error{
        unsupported_format_error("unsupported dataframe column type")};
  }
  const auto& index = frame.get_index();
  std::vector<column_ptr> accessors;
  accessors.reserve(columns.size());
  for (const auto& column : columns) {
    accessors.push_back(resolve_column(
        frame, std::string(std::get<0>(column).c_str()), std::get<2>(column)));
  }

  sink.append("index", 5U);
  for (const auto& column : columns) {
    sink.push_back(',');
    csv_append_escaped(sink, std::string_view(std::get<0>(column).c_str()));
  }
  sink.push_back('\n');

  for (std::size_t row = 0U; row < index.size(); ++row) {
    append_integral_field(sink, index[row]);
    for (const auto& accessor : accessors) {
      sink.push_back(',');
      append_cell(sink, accessor, row);
    }
    sink.push_back('\n');
  }
}

}  // namespace

std::string canonical_dataframe_csv(const dataframe& frame) {
  std::string output;
  output.reserve(32U + frame.get_index().size() *
                           (20U + frame.shape().second * 12U));
  emit_dataframe_csv(frame, output);
  return output;
}

std::string dataframe_content_sha256(const dataframe& frame) {
  buffered_sha256_sink sink;
  emit_dataframe_csv(frame, sink);
  return sink.finish_hex();
}

data_snapshot::data_snapshot(std::string provider, std::string requested_start,
                             std::string requested_end, std::string as_of,
                             std::string timezone, std::string price_adjustment,
                             std::string content_sha256, dataframe data)
    : provider_(std::move(provider)),
      requested_start_(std::move(requested_start)),
      requested_end_(std::move(requested_end)),
      as_of_(std::move(as_of)),
      timezone_(std::move(timezone)),
      price_adjustment_(std::move(price_adjustment)),
      content_sha256_(std::move(content_sha256)),
      data_(std::move(data)) {}

data_snapshot data_snapshot::from_frame(const dataframe& frame,
                                        std::string provider,
                                        std::string requested_start,
                                        std::string requested_end,
                                        std::string as_of, std::string timezone,
                                        std::string price_adjustment) {
  dataframe copy = frame;
  std::string digest = dataframe_content_sha256(copy);
  return data_snapshot(std::move(provider), std::move(requested_start),
                       std::move(requested_end), std::move(as_of),
                       std::move(timezone), std::move(price_adjustment),
                       std::move(digest), std::move(copy));
}

std::map<std::string, std::string> data_snapshot::identity_kwargs() const {
  return {{"provider", provider_},
          {"requested_start", requested_start_},
          {"requested_end", requested_end_},
          {"as_of", as_of_},
          {"timezone", timezone_},
          {"price_adjustment", price_adjustment_}};
}

std::map<std::string, std::string> data_snapshot::to_manifest_dict() const {
  return {{"schema_version", std::to_string(data_snapshot_schema_version)},
          {"provider", provider_},
          {"requested_start", requested_start_},
          {"requested_end", requested_end_},
          {"as_of", as_of_},
          {"timezone", timezone_},
          {"price_adjustment", price_adjustment_},
          {"content_sha256", content_sha256_}};
}

std::string data_snapshot::to_manifest() const {
  std::string output;
  detail::json_writer writer(output);
  writer.begin_object();
  writer.key("schema_version");
  writer.value_integer(data_snapshot_schema_version);
  writer.key("provider");
  writer.value_string(provider_);
  writer.key("requested_start");
  writer.value_string(requested_start_);
  writer.key("requested_end");
  writer.value_string(requested_end_);
  writer.key("as_of");
  writer.value_string(as_of_);
  writer.key("timezone");
  writer.value_string(timezone_);
  writer.key("price_adjustment");
  writer.value_string(price_adjustment_);
  writer.key("content_sha256");
  writer.value_string(content_sha256_);
  writer.end_object();
  return output;
}

}  // namespace fincore
