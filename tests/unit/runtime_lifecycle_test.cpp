#include <fincore/errors.hpp>
#include <fincore/runtime/runtime.hpp>
#include <fincore/runtime/utilities.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

std::uint64_t current_process_id() noexcept {
#if defined(_WIN32)
  return static_cast<std::uint64_t>(_getpid());
#else
  return static_cast<std::uint64_t>(::getpid());
#endif
}

struct scoped_temp_dir {
  std::filesystem::path dir;

  explicit scoped_temp_dir(const std::string_view prefix) {
    static std::atomic<std::uint64_t> counter{0U};
    const auto ticks = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto seq = counter.fetch_add(1U, std::memory_order_relaxed);
    std::error_code ec;
    auto base = std::filesystem::canonical(
        std::filesystem::temp_directory_path(), ec);
    if (ec || base.empty()) {
      ec.clear();
      base = std::filesystem::temp_directory_path();
    }
    dir = base / (std::string{prefix} + "_" +
                  std::to_string(current_process_id()) + "_" +
                  std::to_string(ticks) + "_" + std::to_string(seq));
    std::filesystem::remove_all(dir, ec);
  }

  ~scoped_temp_dir() {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }

  scoped_temp_dir(const scoped_temp_dir&) = delete;
  scoped_temp_dir& operator=(const scoped_temp_dir&) = delete;
};

TEST(ArtifactBundleLifecycleTest, AddCloseAndSeal) {
  fincore::artifact_bundle bundle;
  bundle.add("report.html", "<html></html>",
             fincore::artifact_descriptor{"text/html", {{"kind", "report"}}});
  EXPECT_EQ(bundle.artifacts.at("report.html"), "<html></html>");
  EXPECT_EQ(bundle.descriptors.at("report.html").media_type, "text/html");
  EXPECT_FALSE(bundle.closed());
  // Closing is idempotent and terminal: it freezes the bundle against further
  // adds and against being written out, and the repeat below asserts that a
  // second close is a no-op rather than an error.
  bundle.close();
  EXPECT_TRUE(bundle.closed());
  bundle.close();
  EXPECT_TRUE(bundle.closed());

  EXPECT_THROW(bundle.add("late.txt", "x"), fincore::fincore_error);
  const scoped_temp_dir closed_dir{"fincore_i8_closed_bundle"};
  EXPECT_THROW(fincore::write_artifact_bundle(bundle, closed_dir.dir),
               fincore::fincore_error);
}

TEST(ArtifactBundleLifecycleTest, RejectsEmptyAndDuplicateNames) {
  fincore::artifact_bundle bundle;
  EXPECT_THROW(bundle.add("", "x"), fincore::fincore_error);
  bundle.add("a.txt", "a");
  EXPECT_THROW(bundle.add("a.txt", "b"), fincore::fincore_error);
  EXPECT_EQ(bundle.artifacts.size(), 1U);
}

TEST(ArtifactBundleLifecycleTest, WritesUnclosedBundle) {
  fincore::artifact_bundle bundle;
  bundle.add("a.txt", "alpha");
  const scoped_temp_dir open_dir{"fincore_i8_open_bundle"};
  fincore::write_artifact_bundle(bundle, open_dir.dir);
  EXPECT_TRUE(std::filesystem::exists(open_dir.dir / "a.txt"));
  EXPECT_TRUE(
      std::filesystem::exists(open_dir.dir / ".fincore-manifest.json"));
}

TEST(OperationSpecTest, ImplementationFingerprintUsesKernelSymbol) {
  fincore::operation_spec spec;
  spec.operation_id = "metrics.alpha";
  spec.capability_id = "metrics.alpha";
  spec.domain = "metrics";
  spec.callable = [](const fincore::runtime_inputs&) {
    return fincore::runtime_value{1.0};
  };
  spec.provenance["kernel_symbol"] = "fincore::alpha";
  EXPECT_EQ(spec.implementation_fingerprint(), "fincore::alpha");

  spec.provenance.clear();
  EXPECT_EQ(spec.implementation_fingerprint(), "metrics:metrics.alpha");
}

TEST(OperationSpecTest, OperationsProviderReturnsStableDeclarations) {
  fincore::operation_spec spec;
  spec.operation_id = "metrics.alpha";
  spec.capability_id = "metrics.alpha";
  spec.domain = "metrics";
  spec.callable = [](const fincore::runtime_inputs&) {
    return fincore::runtime_value{1.0};
  };
  spec.provenance["kernel_symbol"] = "fincore::alpha";
  auto provider = fincore::make_operations_provider({spec});
  const auto first = provider();
  const auto second = provider();
  ASSERT_EQ(first.size(), 1U);
  ASSERT_EQ(second.size(), 1U);
  EXPECT_EQ(first[0].operation_id, "metrics.alpha");
  EXPECT_EQ(first[0].implementation_fingerprint(), "fincore::alpha");
}

TEST(OptionalModuleTest, AvailableIsNoOpAndMissingIsDependencyError) {
  EXPECT_NO_THROW(fincore::load_optional_module("numpy", true));
  try {
    fincore::load_optional_module("pymc", false, "pymc", "bayesian");
    FAIL() << "expected DependencyError";
  } catch (const fincore::fincore_error& error) {
    EXPECT_EQ(error.category(), "DependencyError");
    EXPECT_EQ(error.info().fields.at("dependency"), "pymc");
    EXPECT_EQ(error.info().fields.at("extra"), "bayesian");
    EXPECT_NE(std::string(error.what()).find("optional_dependency_missing"),
              std::string::npos);
  }
}

TEST(OperationCatalogExtensionsTest, SnapshotAndMergeRequireCallables) {
  fincore::operation_spec base;
  base.operation_id = "metrics.alpha";
  base.capability_id = "metrics.alpha";
  base.domain = "metrics";
  base.callable = [](const fincore::runtime_inputs&) {
    return fincore::runtime_value{1.0};
  };
  base.provenance["kernel_symbol"] = "fincore::alpha";
  const fincore::operation_catalog catalog({base});
  EXPECT_FALSE(catalog.extension_snapshot().has_value());

  fincore::extensions::extension_operation extension;
  extension.operation_id = "extension.demo.echo";
  extension.capability_id = "extension.demo.echo";
  extension.domain = "extensions";
  extension.implementation_fingerprint = "demo:echo";
  extension.provenance["kernel_symbol"] = "demo:echo";
  const fincore::extensions::extension_snapshot extension_snapshot({extension});

  std::map<std::string,
           std::function<fincore::runtime_value(const fincore::runtime_inputs&)>>
      callables;
  callables["extension.demo.echo"] = [](const fincore::runtime_inputs&) {
    return fincore::runtime_value{42.0};
  };
  const auto merged = catalog.with_extensions(extension_snapshot, callables);
  EXPECT_EQ(merged.operation_ids().size(), 2U);
  ASSERT_TRUE(merged.extension_snapshot().has_value());
  EXPECT_EQ(merged.extension_snapshot()->digest(), extension_snapshot.digest());
  EXPECT_EQ(merged.resolve("extension.demo.echo").implementation_fingerprint(),
            "demo:echo");
  EXPECT_NE(merged.digest(), catalog.digest());

  EXPECT_THROW(catalog.with_extensions(extension_snapshot, {}),
               fincore::input_error);
  // A catalog accepts one extension snapshot only: this call supplies every
  // callable yet still fails, so the rejection is about the binding the merged
  // catalog already carries, not about missing callables.
  EXPECT_THROW(merged.with_extensions(extension_snapshot, callables),
               fincore::input_error);
}

}  // namespace
