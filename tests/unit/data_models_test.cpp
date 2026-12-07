#include <fincore/calendar.hpp>
#include <fincore/data.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/detail/digest.hpp>
#include <fincore/errors.hpp>

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

fincore::dataframe make_prices() {
  fincore::dataframe frame;
  frame.load_index(std::vector<fincore::timestamp>{
      fincore::utc_timestamp(2020, 1, 2), fincore::utc_timestamp(2020, 1, 3),
      fincore::utc_timestamp(2020, 1, 6)});
  frame.load_column<double>(
      "Adj Close", std::vector<double>{100.0, 110.0, 99.0},
      hmdf::nan_policy::dont_pad_with_nans);
  frame.load_column<double>(
      "Close", std::vector<double>{101.0, 111.0, 100.0},
      hmdf::nan_policy::dont_pad_with_nans);
  return frame;
}

class fake_provider final : public fincore::data_provider {
 public:
  std::string provider_name() const override { return "Fake"; }

  fincore::dataframe fetch(std::string_view symbol, std::string_view,
                           std::string_view, std::string_view,
                           bool) const override {
    if (symbol == "BAD") {
      throw std::runtime_error(
          "no data for BAD from https://api.example/query?function=DAILY&apikey=SUPER_SECRET_KEY&symbol=BAD (Bearer tok_live_999)");
    }
    if (symbol == "AUTH_LEAK") {
      throw std::runtime_error(
          "upstream feed://svc_user:TOP_SECRET_PW@feed.invalid/v1?client_secret=CS_777&password=PW_888 [Basic dXNlcjpwYXNz, x-api-key: XKEY_999, Token TOK_555]");
    }
    return make_prices();
  }

  std::map<std::string, std::string> get_info(
      std::string_view symbol) const override {
    return {{"symbol", std::string(symbol)}, {"name", "Fake Corp"}};
  }
};

TEST(RequestPolicyTest, DefaultsAndValidation) {
  fincore::request_policy policy;
  EXPECT_DOUBLE_EQ(policy.connect_timeout, 10.0);
  EXPECT_DOUBLE_EQ(policy.read_timeout, 30.0);
  EXPECT_DOUBLE_EQ(policy.total_timeout, 60.0);
  EXPECT_EQ(policy.max_attempts, 3);
  EXPECT_NO_THROW(policy.validate());
  EXPECT_THROW(fincore::request_policy(0.0, 30.0, 60.0, 3),
               fincore::fincore_error);
  EXPECT_THROW(fincore::request_policy(10.0, -1.0, 60.0, 3),
               fincore::fincore_error);
  EXPECT_THROW(fincore::request_policy(std::numeric_limits<double>::quiet_NaN(),
                                       30.0, 60.0, 3),
               fincore::fincore_error);
  EXPECT_THROW(fincore::request_policy(10.0, 30.0,
                                       std::numeric_limits<double>::infinity(),
                                       3),
               fincore::fincore_error);
  EXPECT_THROW(fincore::request_policy(10.0, 30.0, 60.0, 0),
               fincore::fincore_error);
}

TEST(RequestPolicyTest, RetryClassificationAndAttempts) {
  const fincore::request_policy policy;
  EXPECT_TRUE(policy.should_retry(fincore::transport_error_kind::connection));
  EXPECT_TRUE(policy.should_retry(fincore::transport_error_kind::timeout));
  EXPECT_TRUE(
      policy.should_retry(fincore::transport_error_kind::operating_system));
  EXPECT_FALSE(policy.should_retry(fincore::transport_error_kind::validation));
  EXPECT_FALSE(policy.should_retry(fincore::transport_error_kind::none));
  EXPECT_EQ(policy.remaining_attempts(1), 2);
  EXPECT_EQ(policy.remaining_attempts(3), 0);
  EXPECT_EQ(policy.remaining_attempts(9), 0);
}

TEST(DataProviderTest, ValidateDatesParsesIsoAndRejectsInvalidOrder) {
  const auto [start, end] =
      fincore::data_provider::validate_dates("2020-01-01", "2020-12-31");
  EXPECT_EQ(start, fincore::utc_timestamp(2020, 1, 1));
  EXPECT_EQ(end, fincore::utc_timestamp(2020, 12, 31));

  const auto [with_time_start, with_time_end] =
      fincore::data_provider::validate_dates("2020-01-01T09:30:00",
                                             "2020-01-02 16:00:00");
  EXPECT_EQ(with_time_start, fincore::utc_timestamp(2020, 1, 1, 9, 30));
  EXPECT_EQ(with_time_end, fincore::utc_timestamp(2020, 1, 2, 16, 0));

  const auto [utc_z_start, utc_offset_end] =
      fincore::data_provider::validate_dates("2020-01-01T09:30:00Z",
                                             "2020-01-02T16:00:00.250000+00:00");
  EXPECT_EQ(utc_z_start, fincore::utc_timestamp(2020, 1, 1, 9, 30));
  EXPECT_EQ(utc_offset_end,
            fincore::utc_timestamp(2020, 1, 2, 16, 0, 0, 250000000U));
  EXPECT_THROW(fincore::data_provider::validate_dates("2020-01-01Z",
                                                      "2020-01-02"),
               fincore::fincore_error);
  EXPECT_THROW(fincore::data_provider::validate_dates("2020-01-01T09:30:00+08:00",
                                                      "2020-01-02T16:00:00Z"),
               fincore::fincore_error);

  EXPECT_THROW(fincore::data_provider::validate_dates("2020-01-01",
                                                      "2020-01-01"),
               fincore::fincore_error);
  EXPECT_THROW(fincore::data_provider::validate_dates("not-a-date",
                                                      "2020-01-01"),
               fincore::fincore_error);
  EXPECT_THROW(fincore::data_provider::validate_dates("2020-02-30",
                                                      "2020-03-01"),
               fincore::fincore_error);
}

TEST(DataProviderTest, ToReturnsUsesAdjCloseAndFallsBackToClose) {
  const fake_provider provider;
  const auto prices = make_prices();
  const auto returns = provider.to_returns(prices);
  ASSERT_EQ(returns.size(), 2U);
  EXPECT_DOUBLE_EQ(returns[0], 0.1);
  EXPECT_DOUBLE_EQ(returns[1], -0.1);

  fincore::dataframe close_only;
  close_only.load_index(std::vector<fincore::timestamp>{
      fincore::utc_timestamp(2020, 1, 2), fincore::utc_timestamp(2020, 1, 3)});
  close_only.load_column<double>(
      "Close", std::vector<double>{50.0, 75.0},
      hmdf::nan_policy::dont_pad_with_nans);
  const auto fallback = provider.to_returns(close_only, "Adj Close");
  ASSERT_EQ(fallback.size(), 1U);
  EXPECT_DOUBLE_EQ(fallback[0], 0.5);
}

TEST(DataProviderTest, ToReturnsDropsNaNButKeepsInfiniteChange) {
  const fake_provider provider;
  fincore::dataframe frame;
  frame.load_index(std::vector<fincore::timestamp>{
      fincore::utc_timestamp(2020, 1, 2), fincore::utc_timestamp(2020, 1, 3),
      fincore::utc_timestamp(2020, 1, 6), fincore::utc_timestamp(2020, 1, 7)});
  frame.load_column<double>(
      "Close", std::vector<double>{0.0, 5.0, std::nan(""), 7.0},
      hmdf::nan_policy::dont_pad_with_nans);
  // The NaN row drops both of its pairs, so 5.0 is never paired across the hole.
  // The one survivor is the 0.0 to 5.0 step, and a zero base yields an infinite
  // change rather than being skipped, which is why the expectation is isinf.
  const auto returns = provider.to_returns(frame);
  ASSERT_EQ(returns.size(), 1U);
  EXPECT_TRUE(std::isinf(returns[0]));
  EXPECT_GT(returns[0], 0.0);
}

TEST(DataProviderTest, FetchMultipleNonStrictReturnsEmptyFailure) {
  const fake_provider provider;
  const auto results = provider.fetch_multiple({"GOOD", "BAD"}, "2020-01-01",
                                               "2020-12-31");
  ASSERT_EQ(results.size(), 2U);
  EXPECT_EQ(results.at("GOOD").get_index().size(), 3U);
  EXPECT_TRUE(results.at("BAD").get_index().empty());
}

TEST(DataProviderTest, FetchMultipleStrictRaisesBatchFetchError) {
  const fake_provider provider;
  try {
    provider.fetch_multiple({"GOOD", "BAD"}, "2020-01-01", "2020-12-31",
                            "1d", std::nullopt, true);
    FAIL() << "expected batch_fetch_error";
  } catch (const fincore::batch_fetch_error& error) {
    EXPECT_EQ(error.category(), "BatchFetchError");
    EXPECT_EQ(error.provider(), "Fake");
    ASSERT_EQ(error.errors().size(), 1U);
    EXPECT_NE(error.errors().at("BAD").find("no data for BAD"),
              std::string::npos);
    EXPECT_NE(error.errors().at("BAD").find("apikey=***"),
              std::string::npos);
    EXPECT_EQ(error.errors().at("BAD").find("SUPER_SECRET_KEY"),
              std::string::npos);
    EXPECT_EQ(error.errors().at("BAD").find("tok_live_999"),
              std::string::npos);
    ASSERT_EQ(error.partial_results().size(), 1U);
    EXPECT_TRUE(error.partial_results().count("GOOD") == 1U);
    EXPECT_NE(std::string(error.what()).find("1 symbol(s)"), std::string::npos);
  }

  try {
    provider.fetch_multiple({"AUTH_LEAK"}, "2020-01-01T00:00:00Z",
                            "2020-12-31T23:59:59+00:00", "1d", std::nullopt,
                            true);
    FAIL() << "expected batch_fetch_error";
  } catch (const fincore::batch_fetch_error& error) {
    const std::string& msg = error.errors().at("AUTH_LEAK");
    EXPECT_NE(msg.find("feed://svc_user:***@feed.invalid"), std::string::npos);
    EXPECT_NE(msg.find("client_secret=***"), std::string::npos);
    EXPECT_NE(msg.find("password=***"), std::string::npos);
    EXPECT_NE(msg.find("Basic ***"), std::string::npos);
    EXPECT_NE(msg.find("x-api-key: ***"), std::string::npos);
    EXPECT_NE(msg.find("Token ***"), std::string::npos);
    EXPECT_EQ(msg.find("TOP_SECRET_PW"), std::string::npos);
    EXPECT_EQ(msg.find("CS_777"), std::string::npos);
    EXPECT_EQ(msg.find("PW_888"), std::string::npos);
    EXPECT_EQ(msg.find("dXNlcjpwYXNz"), std::string::npos);
    EXPECT_EQ(msg.find("XKEY_999"), std::string::npos);
    EXPECT_EQ(msg.find("TOK_555"), std::string::npos);
  }
}

TEST(DataSnapshotTest, FromFrameIsContentAddressedAndDefensivelyCopied) {
  auto frame = make_prices();
  auto snapshot = fincore::data_snapshot::from_frame(
      frame, "offline", "2020-01-01", "2020-12-31", "2020-12-31T23:59:59");
  EXPECT_EQ(snapshot.schema_version(), 1);
  EXPECT_EQ(snapshot.content_sha256().size(), 64U);
  EXPECT_EQ(snapshot.content_sha256(), fincore::dataframe_content_sha256(frame));

  const auto identity = snapshot.identity_kwargs();
  EXPECT_EQ(identity.at("provider"), "offline");
  EXPECT_EQ(identity.at("price_adjustment"), "raw");
  EXPECT_EQ(identity.at("timezone"), "UTC");

  const std::string manifest = snapshot.to_manifest();
  EXPECT_NE(manifest.find("\"schema_version\": 1"), std::string::npos);
  EXPECT_NE(manifest.find("\"content_sha256\""), std::string::npos);
  EXPECT_EQ(manifest.find("api_key"), std::string::npos);

  frame.get_column<double>("Adj Close")[0] = 1.0;
  EXPECT_DOUBLE_EQ(snapshot.stored_data().get_column<double>("Adj Close")[0],
                   100.0);

  // data() returns a copy while stored_data() refers to the snapshot's own frame,
  // so this case separates the two accessors rather than repeating the defensive
  // copy checked just above.
  auto copy = snapshot.data();
  copy.get_column<double>("Adj Close")[0] = -1.0;
  EXPECT_DOUBLE_EQ(snapshot.stored_data().get_column<double>("Adj Close")[0],
                   100.0);
}

TEST(DataSnapshotTest, CanonicalCsvIncludesIndexAndColumns) {
  const auto frame = make_prices();
  const std::string csv = fincore::canonical_dataframe_csv(frame);
  EXPECT_EQ(csv.rfind("index,Adj Close,Close\n", 0U), 0U);
  EXPECT_NE(csv.find("1577923200000000000,100.0,"), std::string::npos);
  EXPECT_EQ(csv.back(), '\n');
  EXPECT_EQ(csv, fincore::canonical_dataframe_csv(frame));

  // Verify unsigned 64-bit values > INT64_MAX do not wrap to negative signed ints.
  fincore::dataframe u64_frame;
  u64_frame.load_index(std::vector<fincore::timestamp>{
      fincore::utc_timestamp(2020, 1, 2)});
  u64_frame.load_column<unsigned long long>(
      "big_id", std::vector<unsigned long long>{18446744073709551615ULL},
      hmdf::nan_policy::dont_pad_with_nans);
  const std::string u64_csv = fincore::canonical_dataframe_csv(u64_frame);
  EXPECT_NE(u64_csv.find(",18446744073709551615\n"), std::string::npos);
  EXPECT_EQ(u64_csv.find(",-1\n"), std::string::npos);

  // Verify multi-chunk (> 16 KB) streaming SHA-256 matches canonical CSV digest.
  fincore::dataframe large_frame;
  constexpr std::size_t rows = 600U;
  std::vector<fincore::timestamp> idx(rows);
  std::vector<double> vals(rows);
  std::vector<bool> flags(rows);
  std::vector<std::string> notes(rows);
  for (std::size_t r = 0U; r < rows; ++r) {
    idx[r] = fincore::utc_timestamp(2020, 1, 2) +
             static_cast<fincore::timestamp>(r) * 86'400'000'000'000LL;
    if (r % 17U == 0U) {
      vals[r] = std::numeric_limits<double>::quiet_NaN();
    } else if (r % 29U == 0U) {
      vals[r] = (r % 2U == 0U) ? std::numeric_limits<double>::infinity()
                               : -std::numeric_limits<double>::infinity();
    } else {
      vals[r] = static_cast<double>(r) * 1.125 - 50.0;
    }
    flags[r] = (r % 3U == 0U);
    notes[r] = "note,\"row\" #" + std::to_string(r);
  }
  large_frame.load_index(std::move(idx));
  large_frame.load_column<double>("val", std::move(vals),
                                  hmdf::nan_policy::dont_pad_with_nans);
  large_frame.load_column<bool>("flag", std::move(flags),
                                hmdf::nan_policy::dont_pad_with_nans);
  large_frame.load_column<std::string>("note,col", std::move(notes),
                                       hmdf::nan_policy::dont_pad_with_nans);
  const std::string large_csv = fincore::canonical_dataframe_csv(large_frame);
  ASSERT_GT(large_csv.size(), 24000U);
  const std::string expected_sha = fincore::detail::sha256_hex(
      std::span<const std::uint8_t>(
          reinterpret_cast<const std::uint8_t*>(large_csv.data()),
          large_csv.size()));
  EXPECT_EQ(fincore::dataframe_content_sha256(large_frame), expected_sha);
}

}  // namespace
