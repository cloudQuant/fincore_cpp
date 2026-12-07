#include "research_detailed_prep.hpp"

namespace fincore {
using namespace research_detailed_prep_internal;

namespace {

research_detailed_detail::detailed_export_evaluation
evaluate_factor_research_detailed_impl(
    const std::string_view factor_name, const factor_series& factors,
    const dataframe& prices, const research_spec& spec,
    research_detailed_detail::detailed_export_sink* const export_sink) {
    if (factor_name.empty()) {
        throw factor_data_error{"factor name must not be empty"};
    }
    if (factors.dates.size() != factors.assets.size() ||
        factors.dates.size() != factors.values.size()) {
        throw factor_data_error{
            "factor dates, assets and values must have equal lengths"};
    }
    if (spec.label == "precomputed") {
        throw factor_data_error{
            "precomputed labels require the precomputed evaluator"};
    }
    if (spec.preprocess != "none" &&
        spec.preprocess != "cross_section_rank" &&
        spec.preprocess != "cross_section_zscore") {
        throw factor_data_error{
            "preprocess must be cross_section_rank, cross_section_zscore or "
            "none"};
    }
    if (spec.min_assets < 1 || spec.min_quantile_assets < 1) {
        throw factor_data_error{
            "min_assets and min_quantile_assets must be positive integers"};
    }
    if (spec.quantiles < 2) {
        throw factor_data_error{"quantiles must be at least two"};
    }
    std::set<int> unique_stability_lags;
    for (const int lag : spec.stability_lags) {
        if (lag <= 0) {
            throw factor_data_error{
                "stability_lags must contain positive integers"};
        }
        if (!unique_stability_lags.insert(lag).second) {
            throw factor_data_error{
                "stability_lags must not contain duplicates"};
        }
    }
    if (!spec.combinations.empty() || !spec.comparisons.empty()) {
        throw factor_data_error{
            "single-factor detailed evaluation does not support combinations "
            "or comparisons"};
    }
    for (const auto& [name, direction] : spec.direction_overrides) {
        if (name != factor_name) {
            throw factor_data_error{
                "direction_overrides names an unknown factor: " + name};
        }
        if (direction != -1 && direction != 1) {
            throw factor_data_error{
                "factor directions must be +1 or -1"};
        }
    }
    for (const auto& [asset, group] : spec.groups) {
        static_cast<void>(group);
        if (asset.empty()) {
            throw factor_data_error{"groups must have non-empty asset names"};
        }
    }

    const int direction = spec.direction_overrides.contains(
                              std::string{factor_name})
                              ? spec.direction_overrides.at(
                                    std::string{factor_name})
                              : 1;
    research_spec validation_spec = spec;
    validation_spec.direction_overrides.clear();
    validation_spec.groups.clear();
    validation_spec.combinations.clear();
    validation_spec.comparisons.clear();
    validation_spec.preprocess = "none";
    // Shared validation returns a source-order index view, avoiding an
    // intermediate owning panel. Reading original values here preserves
    // infinities and NaNs that the legacy validation panel canonicalizes.
    std::vector<std::size_t> ordered_source_rows =
        research_detailed_detail::select_panel_source_rows(
            factors, validation_spec);
    const auto source_row_less = [&factors](const std::size_t left,
                                            const std::size_t right) {
        return std::tie(factors.dates[left], factors.assets[left]) <
               std::tie(factors.dates[right], factors.assets[right]);
    };
    if (!std::is_sorted(ordered_source_rows.begin(),
                        ordered_source_rows.end(), source_row_less)) {
        std::sort(ordered_source_rows.begin(), ordered_source_rows.end(),
                  source_row_less);
    }
    const std::size_t panel_n = ordered_source_rows.size();
    factor_series panel;
    panel.dates.reserve(panel_n);
    panel.assets.reserve(panel_n);
    panel.values.reserve(panel_n);
    std::unordered_map<std::string_view, std::uint32_t> raw_asset_ids;
    raw_asset_ids.reserve(256U);
    std::vector<std::string_view> unique_asset_views;
    unique_asset_views.reserve(256U);
    std::vector<std::uint32_t> row_raw_aid(panel_n, 0U);
    std::size_t panel_stride = 0U;
    for (std::size_t i = 0U; i < panel_n; ++i) {
        const std::size_t source_index = ordered_source_rows[i];
        const timestamp d = factors.dates[source_index];
        const auto& asset = factors.assets[source_index];
        if (panel_stride == 0U && i > 0U && d != panel.dates[0]) {
            panel_stride = i;
        }
        panel.dates.push_back(d);
        panel.assets.push_back(asset);
        panel.values.push_back(
            factors.values[source_index] * static_cast<double>(direction));
        if (panel_stride > 0U && i >= panel_stride &&
            panel.assets[i] == panel.assets[i - panel_stride]) {
            row_raw_aid[i] = row_raw_aid[i - panel_stride];
        } else {
            const std::string_view sv{panel.assets.back()};
            auto [it, inserted] = raw_asset_ids.try_emplace(
                sv, static_cast<std::uint32_t>(unique_asset_views.size()));
            if (inserted) {
                unique_asset_views.push_back(sv);
            }
            row_raw_aid[i] = it->second;
        }
    }
    const std::size_t unique_asset_count = unique_asset_views.size();
    const bool has_custom_groups = !spec.groups.empty();
    static const std::string default_group_label{"default"};
    std::vector<const std::string*> asset_group_ptr(
        unique_asset_count, &default_group_label);
    if (has_custom_groups) {
        for (std::size_t a = 0U; a < unique_asset_count; ++a) {
            const auto git =
                spec.groups.find(std::string{unique_asset_views[a]});
            if (git == spec.groups.end()) {
                throw factor_data_error{
                    "groups do not cover every evaluated asset"};
            }
            asset_group_ptr[a] = &git->second;
        }
    }
    std::vector<std::size_t> lex_order(unique_asset_count);
    std::iota(lex_order.begin(), lex_order.end(), 0U);
    std::sort(lex_order.begin(), lex_order.end(),
              [&unique_asset_views](const std::size_t lhs,
                                    const std::size_t rhs) {
                  return unique_asset_views[lhs] < unique_asset_views[rhs];
              });
    std::vector<std::uint32_t> raw_to_lex_aid(unique_asset_count, 0U);
    for (std::size_t pos = 0U; pos < unique_asset_count; ++pos) {
        raw_to_lex_aid[lex_order[pos]] = static_cast<std::uint32_t>(pos);
    }
    std::vector<std::uint32_t> panel_lex_aid(panel_n, 0U);
    for (std::size_t i = 0U; i < panel_n; ++i) {
        panel_lex_aid[i] = raw_to_lex_aid[row_raw_aid[i]];
    }

    const auto price_column_infos = prices.get_columns_info<double>();
    const auto double_price_column_count = static_cast<std::size_t>(
        std::count_if(price_column_infos.begin(), price_column_infos.end(),
                      [](const auto& info) {
                          return std::get<2>(info) == typeid(double);
                      }));
    std::unordered_set<std::string_view> available_price_columns;
    available_price_columns.reserve(double_price_column_count * 2U + 4U);
    for (const auto& info : price_column_infos) {
        if (std::get<2>(info) == typeid(double)) {
            available_price_columns.emplace(std::get<0>(info).c_str());
        }
    }
    std::vector<std::string> missing_price_columns;
    for (const auto sv : unique_asset_views) {
        if (!available_price_columns.contains(sv)) {
            missing_price_columns.emplace_back(sv);
        }
    }
    if (!missing_price_columns.empty()) {
        throw factor_data_error{
            "prices are missing target assets: " +
            csv_list(missing_price_columns)};
    }

    detailed_factor_order_cache factor_order_cache{panel};
    std::size_t collapsed_cross_sections = 0U;
    // The panel was canonicalized by (date, asset) above, so each date is one
    // contiguous row range. Reuse rank scratch across dates and retain its
    // owned sorted orders only for rank preprocessing.
    std::vector<std::size_t> rank_order;
    std::vector<std::size_t> rank_sort_scratch;
    for (std::size_t date_begin = 0U; date_begin < panel.dates.size();) {
        std::size_t date_end = date_begin + 1U;
        while (date_end < panel.dates.size() &&
               panel.dates[date_end] == panel.dates[date_begin]) {
            ++date_end;
        }
        const auto date_values = std::span<const double>{panel.values}.subspan(
            date_begin, date_end - date_begin);
        const bool had_finite = std::any_of(
            date_values.begin(), date_values.end(),
            [](const double value) { return std::isfinite(value); });
        preprocess_cross_section(date_begin, date_end, panel, spec.preprocess,
                                 rank_order, rank_sort_scratch);
        if (spec.preprocess == "cross_section_rank") {
            // Ranking preprocess already owns a sorted non-NaN row order.
            // Its outputs are all finite, so preserve that order for the
            // horizon qcut and stability passes without another sort.
            factor_order_cache.sorted_finite_rows_by_date.emplace(
                panel.dates[date_begin], rank_order);
        }
        const bool has_finite = std::any_of(
            date_values.begin(), date_values.end(),
            [](const double value) { return std::isfinite(value); });
        if (had_finite && !has_finite) {
            ++collapsed_cross_sections;
        }
        date_begin = date_end;
    }

    research_detailed_result result;
    if (collapsed_cross_sections != 0U) {
        append_diagnostic(
            result, std::string{factor_name}, "preprocess", "warning",
            "preprocess_collapsed_cross_section",
            std::to_string(collapsed_cross_sections) +
                " cross-sections for factor " + python_repr(factor_name) +
                " became fully undefined under preprocess=" +
                python_repr(spec.preprocess));
    }

    auto label_input = research_detailed_detail::build_detailed_label_input(
        panel, prices, spec);
    const std::size_t signal_rows = panel.dates.size();
    if (export_sink != nullptr) {
        export_sink->write_signals({
            std::span<const timestamp>{panel.dates},
            std::span<const std::string>{panel.assets},
            std::span<const std::size_t>{ordered_source_rows},
            std::span<const double>{factors.values},
            std::span<const double>{panel.values}, factor_name,
            spec.preprocess, direction, &spec.groups});
    } else {
        result.signals.reserve(signal_rows);
        for (std::size_t row = 0; row < signal_rows; ++row) {
            const double adjusted =
                factors.values[ordered_source_rows[row]] *
                static_cast<double>(direction);
            result.signals.push_back(
                {panel.dates[row], panel.assets[row], std::string{factor_name},
                 direction, adjusted, panel.values[row], spec.preprocess,
                 *asset_group_ptr[row_raw_aid[row]]});
        }
    }
    ordered_source_rows = {};
    row_raw_aid = {};
    raw_asset_ids.clear();
    lex_order = {};
    raw_to_lex_aid = {};
    std::vector<unsigned char> has_any_label(panel.dates.size(), 0U);
    std::size_t label_rows = 0U;
    if (export_sink != nullptr) {
        export_sink->begin_labels();
    } else {
        result.labels.reserve(panel.dates.size() * label_input.horizons.size());
    }
    for (const auto& horizon : label_input.horizons) {
        if (horizon.label_values.size() != panel.dates.size()) {
            throw factor_data_error{
                "each detailed label horizon must match the panel row count"};
        }
        if (export_sink != nullptr) {
            if (panel.dates.size() >
                std::numeric_limits<std::size_t>::max() - label_rows) {
                throw factor_data_error{
                    "detailed research label row count overflow"};
            }
            label_rows += panel.dates.size();
            export_sink->write_label_horizon(
                std::span<const timestamp>{panel.dates},
                std::span<const std::string>{panel.assets}, horizon,
                std::span<unsigned char>{has_any_label});
        } else {
            for (std::size_t row = 0; row < panel.dates.size(); ++row) {
                const double value = horizon.label_values[row];
                if (std::isfinite(value)) {
                    has_any_label[row] = 1U;
                }
                result.labels.push_back({panel.dates[row], panel.assets[row],
                                         horizon.period, value});
            }
        }
    }
    if (export_sink != nullptr) {
        export_sink->finish_labels();
    } else {
        label_rows = result.labels.size();
    }
    const std::size_t label_cells = static_cast<std::size_t>(std::count(
        has_any_label.begin(), has_any_label.end(), 1U));
    std::size_t evaluable_cells = 0U;
    for (std::size_t row = 0; row < panel.dates.size(); ++row) {
        if (has_any_label[row] != 0U && std::isfinite(panel.values[row])) {
            ++evaluable_cells;
        }
    }

    std::vector<std::size_t> n_dates;
    n_dates.reserve(label_input.horizons.size());
    for (std::size_t horizon = 0; horizon < label_input.horizons.size();
         ++horizon) {
        const auto& input = label_input.horizons[horizon];
        const auto finite_factor = count_finite(panel.values);
        const auto finite_label = count_finite(input.label_values);
        const std::string factor{factor_name};
        if (finite_factor == 0U) {
            append_diagnostic(
                result, factor, "prepare", "error", "no_finite_factor",
                "factor " + python_repr(factor_name) +
                    " has no finite values in the study window");
            continue;
        }
        if (finite_label == 0U) {
            append_diagnostic(
                result, factor, "prepare", "error", "no_labels",
                "forward returns " + python_repr(input.period) +
                    " are unavailable for every " + python_repr(factor_name) +
                    " cell");
            continue;
        }

        detailed_horizon_workspace prepared;
        try {
            prepared = prepare_detailed_horizon(
                panel, input.label_values, spec, factor_order_cache,
                rank_sort_scratch);
        } catch (const factor_loss_exceeded& error) {
            append_diagnostic(
                result, factor, "prepare", "error", "max_loss_exceeded",
                std::string{error.what()} + " (period " + input.period +
                    ", factor " + python_repr(factor_name) + ")");
            continue;
        } catch (const factor_data_error& error) {
            append_diagnostic(
                result, factor, "prepare", "warning", "preparation_failed",
                "period " + input.period + ", factor " +
                    python_repr(factor_name) + ": " + error.what());
            continue;
        }
        if (prepared.panel_rows.empty()) {
            append_diagnostic(
                result, factor, "prepare", "warning", "no_evaluable_cells",
                "period " + input.period + ", factor " +
                    python_repr(factor_name) +
                    " has no rows after cleaning and binning");
            continue;
        }

        std::size_t skipped_dates = 0U;
        std::vector<double> factors_on_date;
        std::vector<double> returns_on_date;
        std::size_t largest_date_run = 0U;
        for (const auto& run : prepared.date_runs) {
            largest_date_run =
                std::max(largest_date_run, run.end - run.begin);
        }
        factors_on_date.reserve(largest_date_run);
        returns_on_date.reserve(largest_date_run);
        for (const auto& run : prepared.date_runs) {
            factors_on_date.clear();
            returns_on_date.clear();
            for (std::size_t index = run.begin; index < run.end; ++index) {
                const std::size_t row = prepared.panel_rows[index];
                factors_on_date.push_back(panel.values[row]);
                returns_on_date.push_back(input.label_values[row]);
            }
            if (factors_on_date.size() <
                static_cast<std::size_t>(spec.min_assets)) {
                ++skipped_dates;
                continue;
            }
            const auto return_ranks =
                average_ranks_including_infinities(returns_on_date,
                                                   rank_sort_scratch);
            const std::span<const double> factor_rank_span{
                prepared.factor_ranks.data() + run.begin,
                run.end - run.begin};
            const double ic = pearson(
                std::span<const double>{factors_on_date},
                std::span<const double>{returns_on_date});
            const double rank_ic = pearson(
                factor_rank_span, std::span<const double>{return_ranks});
            const std::size_t first_panel_row =
                prepared.panel_rows[run.begin];
            result.ic.push_back(
                {panel.dates[first_panel_row], factor, input.period, ic,
                 rank_ic, factors_on_date.size()});
        }
        if (skipped_dates != 0U) {
            append_diagnostic(
                result, factor, "ic", "warning", "insufficient_assets",
                "period " + input.period + ", factor " +
                    python_repr(factor_name) + ": " +
                    std::to_string(skipped_dates) +
                    " dates had fewer than min_assets=" +
                    std::to_string(spec.min_assets) + " evaluable assets");
        }
        const std::size_t quantile_count =
            prepared.available_quantiles.size();
        const std::size_t date_count = prepared.date_runs.size();
        std::vector<std::size_t> quantile_slots(
            static_cast<std::size_t>(spec.quantiles) + 1U,
            std::numeric_limits<std::size_t>::max());
        for (std::size_t quantile = 0; quantile < quantile_count;
             ++quantile) {
            const int value = prepared.available_quantiles[quantile];
            quantile_slots[static_cast<std::size_t>(value)] = quantile;
        }
        std::vector<double> daily_sums(date_count * quantile_count, 0.0);
        std::vector<std::size_t> daily_counts(date_count * quantile_count, 0U);
        for (std::size_t date = 0; date < date_count; ++date) {
            const auto& run = prepared.date_runs[date];
            for (std::size_t index = run.begin; index < run.end; ++index) {
                const std::size_t row = prepared.panel_rows[index];
                const double value = input.label_values[row];
                if (!std::isfinite(value)) {
                    continue;
                }
                const std::size_t slot = quantile_slots[
                    static_cast<std::size_t>(prepared.quantiles[index])];
                const std::size_t cell = date * quantile_count + slot;
                // Match the generic mean helper's per-bucket insertion and
                // std::accumulate order: panel rows are date/asset ordered.
                daily_sums[cell] += value;
                ++daily_counts[cell];
            }
        }
        const auto daily_mean = [&daily_sums, &daily_counts,
                                 quantile_count](const std::size_t date,
                                                 const std::size_t quantile) {
            const std::size_t cell = date * quantile_count + quantile;
            if (daily_counts[cell] == 0U) {
                return nan;
            }
            return daily_sums[cell] /
                   static_cast<double>(daily_counts[cell]);
        };
        std::size_t filtered_quantiles = 0U;
        for (std::size_t quantile = 0; quantile < quantile_count;
             ++quantile) {
            const int quantile_value =
                prepared.available_quantiles[quantile];
            for (std::size_t date = 0; date < date_count; ++date) {
                const std::size_t cell = date * quantile_count + quantile;
                const std::size_t observations = daily_counts[cell];
                if (observations == 0U) {
                    continue;
                }
                const double mean = daily_mean(date, quantile);
                if (!std::isfinite(mean)) {
                    continue;
                }
                if (observations <
                    static_cast<std::size_t>(spec.min_quantile_assets)) {
                    ++filtered_quantiles;
                    continue;
                }
                const std::size_t first_panel_row =
                    prepared.panel_rows[prepared.date_runs[date].begin];
                result.quantile_returns.push_back(
                    {panel.dates[first_panel_row], factor, input.period,
                     quantile_value, mean, observations});
            }
        }
        if (filtered_quantiles != 0U) {
            append_diagnostic(
                result, factor, "quantile", "warning", "min_quantile_assets",
                "period " + input.period + ", factor " +
                    python_repr(factor_name) + ": dropped " +
                    std::to_string(filtered_quantiles) +
                    " quantile observations below min_quantile_assets=" +
                    std::to_string(spec.min_quantile_assets));
        }

        if (quantile_count >= 2U) {
            const int bottom = prepared.available_quantiles.front();
            const int top = prepared.available_quantiles.back();
            const std::size_t bottom_slot = 0U;
            const std::size_t top_slot = quantile_count - 1U;
            for (std::size_t date = 0; date < date_count; ++date) {
                if (daily_counts[date * quantile_count + bottom_slot] == 0U ||
                    daily_counts[date * quantile_count + top_slot] == 0U) {
                    continue;
                }
                const double high = daily_mean(date, top_slot);
                const double low = daily_mean(date, bottom_slot);
                if (!std::isfinite(high) || !std::isfinite(low)) {
                    continue;
                }
                const std::size_t first_panel_row =
                    prepared.panel_rows[prepared.date_runs[date].begin];
                result.spreads.push_back(
                    {panel.dates[first_panel_row], factor, input.period,
                     high - low, top, bottom});
            }
        } else {
            append_diagnostic(
                result, factor, "quantile", "warning",
                "quantile_spread_unavailable",
                "factor " + python_repr(factor_name) +
                    " has fewer than two populated quantiles");
        }

        const std::size_t lag =
            static_cast<std::size_t>(turnover_lag(input.period));
        const std::size_t bucket_count = date_count * quantile_count;
        std::vector<std::size_t> bucket_offsets(bucket_count + 1U, 0U);
        for (std::size_t cell = 0U; cell < bucket_count; ++cell) {
            bucket_offsets[cell + 1U] =
                bucket_offsets[cell] + daily_counts[cell];
        }
        // Stable counting-sort layout: bucket members retain the prepared
        // (date, asset) order, so each span is already asset-string ordered.
        std::vector<std::size_t> bucket_members(bucket_offsets.back());
        std::vector<std::size_t> bucket_cursors(bucket_count, 0U);
        for (std::size_t cell = 0U; cell < bucket_count; ++cell) {
            bucket_cursors[cell] = bucket_offsets[cell];
        }
        for (std::size_t date = 0U; date < date_count; ++date) {
            const auto& run = prepared.date_runs[date];
            for (std::size_t index = run.begin; index < run.end; ++index) {
                const std::size_t row = prepared.panel_rows[index];
                if (!std::isfinite(input.label_values[row])) {
                    continue;
                }
                const std::size_t slot = quantile_slots[
                    static_cast<std::size_t>(prepared.quantiles[index])];
                const std::size_t cell = date * quantile_count + slot;
                bucket_members[bucket_cursors[cell]++] = row;
            }
        }
        for (std::size_t quantile_slot = 0U;
             quantile_slot < quantile_count; ++quantile_slot) {
            const int quantile =
                prepared.available_quantiles[quantile_slot];
            std::vector<std::size_t> quantile_dates;
            quantile_dates.reserve(date_count);
            for (std::size_t date = 0U; date < date_count; ++date) {
                if (daily_counts[date * quantile_count + quantile_slot] !=
                    0U) {
                    quantile_dates.push_back(date);
                }
            }
            for (std::size_t position = lag;
                 position < quantile_dates.size(); ++position) {
                const std::size_t current_date = quantile_dates[position];
                const std::size_t previous_date =
                    quantile_dates[position - lag];
                const auto& current_run = prepared.date_runs[current_date];
                const std::size_t current_cell =
                    current_date * quantile_count + quantile_slot;
                const std::size_t previous_cell =
                    previous_date * quantile_count + quantile_slot;
                std::size_t current_index = bucket_offsets[current_cell];
                const std::size_t current_end =
                    bucket_offsets[current_cell + 1U];
                std::size_t previous_index = bucket_offsets[previous_cell];
                const std::size_t previous_end =
                    bucket_offsets[previous_cell + 1U];
                std::size_t common = 0U;
                while (current_index < current_end &&
                       previous_index < previous_end) {
                    const std::uint32_t current_aid =
                        panel_lex_aid[bucket_members[current_index]];
                    const std::uint32_t previous_aid =
                        panel_lex_aid[bucket_members[previous_index]];
                    if (current_aid < previous_aid) {
                        ++current_index;
                    } else if (previous_aid < current_aid) {
                        ++previous_index;
                    } else {
                        ++common;
                        ++current_index;
                        ++previous_index;
                    }
                }
                const std::size_t current_count =
                    daily_counts[current_date * quantile_count +
                                 quantile_slot];
                const double turnover =
                    static_cast<double>(current_count - common) /
                    static_cast<double>(current_count);
                if (std::isfinite(turnover)) {
                    const std::size_t first_panel_row =
                        prepared.panel_rows[current_run.begin];
                    result.turnover.push_back(
                        {panel.dates[first_panel_row], factor, input.period,
                         quantile, turnover});
                }
            }
        }
    }

    for (const auto& horizon : label_input.horizons) {
        std::vector<double> pearson_values;
        std::vector<double> rank_values;
        for (const auto& row : result.ic) {
            if (row.period != horizon.period) {
                continue;
            }
            pearson_values.push_back(row.ic);
            rank_values.push_back(row.rank_ic);
        }
        const auto ic_summary = summarize(pearson_values);
        const auto rank_summary = summarize(rank_values);
        n_dates.push_back(ic_summary.count);
        result.ic_summary.push_back(
            {std::string{factor_name}, horizon.period,
             ic_summary.mean, ic_summary.deviation, ic_summary.ratio,
             rank_summary.mean, rank_summary.deviation, rank_summary.ratio,
             ic_summary.count});
    }

    std::vector<double> stability_ranks(panel.dates.size(), nan);
    std::vector<std::size_t> stability_date_offsets{0U};
    for (std::size_t date_begin = 0U; date_begin < panel.dates.size();) {
        std::size_t date_end = date_begin + 1U;
        while (date_end < panel.dates.size() &&
               panel.dates[date_end] == panel.dates[date_begin]) {
            ++date_end;
        }
        const std::size_t count = date_end - date_begin;
        if (spec.preprocess == "cross_section_rank") {
            average_ranks_in_panel_order_into(
                std::span<const double>{panel.values},
                factor_order_cache.sorted_finite_rows_by_date.at(
                    panel.dates[date_begin]),
                std::span<double>{stability_ranks});
        } else {
            average_ranks_including_infinities_into(
                std::span<const double>{panel.values.data() + date_begin,
                                        count},
                std::span<double>{stability_ranks.data() + date_begin,
                                  count},
                rank_sort_scratch);
        }
        stability_date_offsets.push_back(date_end);
        date_begin = date_end;
    }
    const auto stability =
        research_detailed_detail::factor_rank_autocorrelation_ranked_panel(
            panel, std::span<const double>{stability_ranks},
            std::span<const std::size_t>{stability_date_offsets},
            spec.stability_lags);
    for (std::size_t lag = 0; lag < stability.size(); ++lag) {
        const auto summary = summarize(stability[lag].values);
        result.stability.push_back(
            {std::string{factor_name}, spec.stability_lags[lag],
             summary.mean, summary.deviation, summary.count});
        if (summary.count == 0U) {
            append_diagnostic(
                result, std::string{factor_name}, "stability", "warning",
                "stability_lag_unavailable",
                "factor " + python_repr(factor_name) +
                    " has no rank autocorrelation at lag " +
                    std::to_string(spec.stability_lags[lag]));
        }
    }

    const bool any_evaluated = std::any_of(
        n_dates.begin(), n_dates.end(),
        [](const std::size_t value) { return value != 0U; });
    const bool all_evaluated = !n_dates.empty() && std::all_of(
        n_dates.begin(), n_dates.end(),
        [](const std::size_t value) { return value != 0U; });
    result.status = any_evaluated ? "OK" : "UNEVALUABLE";
    const std::string coverage_status =
        !any_evaluated ? "UNEVALUABLE"
                       : (all_evaluated ? "OK" : "PARTIAL");
    result.coverage.push_back(
        {std::string{factor_name}, "factor", direction, panel.dates.size(),
         count_finite(panel.values), label_cells, evaluable_cells,
         coverage_status});
    add_manifest(result, std::string{factor_name}, spec, direction,
                 label_input.periods);
    add_table_counts(result, signal_rows, label_rows);
    research_export_result exported;
    if (export_sink != nullptr) {
        exported = export_sink->finish(result);
    }
    return {std::move(result), signal_rows, label_rows, std::move(exported)};
}

}  // namespace

research_detailed_result evaluate_factor_research_detailed(
    const std::string_view factor_name, const factor_series& factors,
    const dataframe& prices, const research_spec& spec) {
    auto evaluation = evaluate_factor_research_detailed_impl(
        factor_name, factors, prices, spec, nullptr);
    return std::move(evaluation.result);
}

namespace research_detailed_detail {

detailed_export_evaluation evaluate_factor_research_detailed_for_export(
    const std::string_view factor_name, const factor_series& factors,
    const dataframe& prices, const research_spec& spec,
    detailed_export_sink& sink) {
    return evaluate_factor_research_detailed_impl(
        factor_name, factors, prices, spec, &sink);
}

}  // namespace research_detailed_detail

}  // namespace fincore
