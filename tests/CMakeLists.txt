include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(googletest)
set_target_properties(gtest gtest_main PROPERTIES SYSTEM TRUE)
fincore_enable_sanitizers(gtest)
fincore_enable_sanitizers(gtest_main)

add_executable(fincore_tests
    unit/build_contract_test.cpp
    unit/detail_primitives_test.cpp
    unit/calendar_test.cpp
    unit/dataframe_test.cpp
    unit/dataframe_semantics_test.cpp
    unit/errors_test.cpp
    unit/data_models_test.cpp
    unit/extensions_snapshot_test.cpp
    unit/extensions_discovery_test.cpp
    unit/basic_test.cpp
    unit/metrics_helpers_test.cpp
    unit/metrics_frequencies_test.cpp
    unit/metrics_bayesian_pure_test.cpp
    unit/numpy_mt19937_test.cpp
    unit/bayesian_cone_test.cpp
    unit/returns_test.cpp
    unit/drawdown_test.cpp
    unit/consecutive_test.cpp
    unit/ratios_test.cpp
    unit/extended_ratios_test.cpp
    unit/stats_test.cpp
    unit/risk_test.cpp
    unit/extended_risk_test.cpp
    unit/alpha_beta_test.cpp
    unit/extended_alpha_beta_test.cpp
    unit/annual_alpha_beta_test.cpp
    unit/timing_test.cpp
    unit/yearly_test.cpp
    unit/metrics_umbrella_test.cpp
    unit/metrics_bayesian_cone_umbrella_test.cpp
    unit/analysis_context_test.cpp
    unit/rolling_engine_test.cpp
    unit/rolling_metrics_test.cpp
    unit/perf_stats_test.cpp
    unit/performance_returns_test.cpp
    unit/performance_cashflows_test.cpp
    unit/performance_inference_test.cpp
    unit/performance_disclosures_test.cpp
    unit/perf_stats_public_header_test.cpp
    unit/positions_test.cpp
    unit/portfolio_models_test.cpp
    unit/transactions_test.cpp
    unit/transaction_mapping_test.cpp
    unit/capacity_test.cpp
    unit/optimization_numerics_test.cpp
    unit/optimization_portfolio_test.cpp
    unit/chart_data_test.cpp
    unit/viz_render_model_test.cpp
    unit/viz_documents_test.cpp
    unit/viz_html_builder_test.cpp
    unit/report_renderers_test.cpp
    unit/factor_calendar_test.cpp
    unit/factor_data_test.cpp
    unit/factor_performance_test.cpp
    unit/factor_costs_test.cpp
    unit/factor_analysis_test.cpp
    unit/report_models_test.cpp
    unit/factor_report_test.cpp
    unit/factor_research_test.cpp
    unit/factor_research_detailed_test.cpp
    unit/stable_double_order_test.cpp
    unit/factor_research_detailed_export_test.cpp
    unit/factor_tears_test.cpp
    unit/factor_pit_test.cpp
    unit/factor_portfolio_test.cpp
    unit/factor_artifacts_test.cpp
    unit/factor_serialization_test.cpp
    unit/factor_timedelta_test.cpp
    unit/factor_workflows_test.cpp
    unit/report_html_test.cpp
    unit/report_risk_test.cpp
    unit/runtime_test.cpp
    unit/runtime_lifecycle_test.cpp
    unit/runtime_operations_metrics_test.cpp
    unit/runtime_operations_portfolio_test.cpp
    unit/runtime_operations_factor_test.cpp
    unit/runtime_utilities_test.cpp
    unit/runtime_serialization_test.cpp
    unit/report_xlsx_test.cpp
    unit/report_portfolio_test.cpp
    unit/risk_garch_test.cpp
    unit/risk_evt_test.cpp
    unit/risk_backtesting_test.cpp
    unit/risk_walk_forward_test.cpp
    unit/risk_report_test.cpp
    unit/risk_models_test.cpp
    unit/round_trips_test.cpp
    unit/perf_attrib_test.cpp
    unit/brinson_test.cpp
    unit/factor_regression_test.cpp
    unit/factor_exposures_test.cpp
    unit/factor_attribution_test.cpp
    unit/factor_prediction_test.cpp
    unit/style_analysis_test.cpp
    unit/style_performance_test.cpp
    unit/style_tilts_test.cpp
    unit/style_regression_attribution_test.cpp
    unit/attribution_umbrella_test.cpp
    unit/attribution_factor_regression_umbrella_test.cpp
    unit/attribution_factor_exposures_umbrella_test.cpp
    unit/attribution_factor_attribution_umbrella_test.cpp
    unit/attribution_factor_prediction_umbrella_test.cpp
    unit/attribution_style_analysis_umbrella_test.cpp
    unit/attribution_style_performance_umbrella_test.cpp
    unit/attribution_style_tilts_umbrella_test.cpp
    unit/attribution_fama_french_test.cpp
    unit/attribution_facades_test.cpp
    unit/attribution_performance_test.cpp
    unit/risk_report_serialization_test.cpp
    unit/simulation_base_test.cpp
    unit/operations_descriptors_test.cpp
    unit/attribution_style_regression_attribution_umbrella_test.cpp
    unit/stress_scenarios_test.cpp
    unit/correlation_breakdown_test.cpp
    unit/simulation_parameters_test.cpp
    unit/bootstrap_distribution_test.cpp
    unit/bootstrap_confidence_interval_test.cpp
    unit/bootstrap_summary_test.cpp
    unit/gbm_paths_test.cpp
    unit/simulation_gbm_paths_umbrella_test.cpp
    unit/latin_hypercube_sampling_test.cpp
    unit/simulation_latin_hypercube_umbrella_test.cpp
    unit/antithetic_variates_test.cpp
    unit/simulation_antithetic_variates_umbrella_test.cpp
    unit/simulation_result_test.cpp
    unit/simulation_result_umbrella_test.cpp
    unit/simulation_gbm_from_returns_umbrella_test.cpp
    unit/simulation_bootstrap_umbrella_test.cpp
    unit/simulation_bootstrap_confidence_interval_umbrella_test.cpp
    unit/simulation_bootstrap_summary_umbrella_test.cpp
    unit/simulation_umbrella_test.cpp
    unit/simulation_correlation_umbrella_test.cpp
    unit/simulation_parameters_umbrella_test.cpp
    unit/monte_carlo_simulation_test.cpp
    unit/monte_carlo_simulation_umbrella_test.cpp)
target_link_libraries(fincore_tests PRIVATE
    fincore::fincore
    GTest::gtest_main)
fincore_enable_warnings(fincore_tests)
fincore_enable_sanitizers(fincore_tests)

include(GoogleTest)
gtest_discover_tests(fincore_tests DISCOVERY_TIMEOUT 30)

if (TARGET fincore_implot)
    add_executable(fincore_implot_tests
        unit/implot_backend_test.cpp)
    target_link_libraries(fincore_implot_tests PRIVATE
        fincore::implot
        implot
        imgui
        GTest::gtest_main)
    fincore_enable_warnings(fincore_implot_tests)
    fincore_enable_sanitizers(fincore_implot_tests)
    gtest_discover_tests(fincore_implot_tests DISCOVERY_TIMEOUT 30)

    add_test(
        NAME ImPlotAdapterCompile
        COMMAND "${CMAKE_COMMAND}"
            "-DBINARY_DIR=${CMAKE_BINARY_DIR}"
            "-DBUILD_CONFIG=$<CONFIG>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/compile/implot_adapter_compile_test.cmake")
endif()

if (FINCORE_ENABLE_ORACLE_CTEST)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set_target_properties(fincore_research_detailed_oracle PROPERTIES EXCLUDE_FROM_ALL FALSE)
    add_test(
        NAME ResearchDetailedOracle
        COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tools/check_research_detailed_oracle.py"
            --probe "$<TARGET_FILE:fincore_research_detailed_oracle>")
endif()
