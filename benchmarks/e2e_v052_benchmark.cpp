#include <fincore/attribution/brinson.hpp>
#include <fincore/attribution/fama_french.hpp>
#include <fincore/attribution/style.hpp>
#include <fincore/dataframe.hpp>
#include <fincore/factor/analysis.hpp>
#include <fincore/factor/data.hpp>
#include <fincore/factor/performance.hpp>
#include <fincore/factor/pit.hpp>
#include <fincore/factor/report.hpp>
#include <fincore/factor/research.hpp>
#include <fincore/factor/research_detailed.hpp>
#include <fincore/metrics/perf_attrib.hpp>
#include <fincore/metrics/perf_stats.hpp>
#include <fincore/metrics/rolling.hpp>
#include <fincore/optimization/frontier.hpp>
#include <fincore/optimization/risk_parity.hpp>
#include <fincore/portfolio/round_trips.hpp>
#include <fincore/report/html.hpp>
#include <fincore/report/models.hpp>
#include <fincore/report/portfolio.hpp>
#include <fincore/risk/evt.hpp>
#include <fincore/risk/garch.hpp>
#include <fincore/rolling_engine.hpp>
#include <fincore/simulation/bootstrap.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using fincore::dataframe;
using fincore::timestamp;

struct Fixture {
    std::int64_t n_fa_dates = 0;
    std::int64_t n_price_dates = 0;
    std::int64_t n_assets = 0;
    std::int64_t n_pit_obs = 0;
    std::int64_t n_pf_dates = 0;
    std::int64_t n_pf_assets = 0;
    std::int64_t n_txns = 0;
    std::int64_t n_boot_draws = 0;
    std::int64_t n_br_sectors = 0;
    std::int64_t n_style_assets = 0;
    std::int64_t n_pa_dates = 0;
    std::int64_t n_ef_dates = 0;

    std::vector<timestamp> price_dates;
    std::vector<double> prices;
    std::vector<double> factor1;
    std::vector<double> factor2;

    std::vector<std::int32_t> pit_asset_idx;
    std::vector<timestamp> pit_as_of;
    std::vector<timestamp> pit_known_at;
    std::vector<timestamp> pit_effective_from;
    std::vector<double> pit_value;
    std::vector<std::uint8_t> pit_in_universe;

    std::vector<double> fm_returns;
    std::vector<double> fm_exposures;

    std::vector<timestamp> pf_dates;
    std::vector<double> pf_returns;
    std::vector<double> pf_benchmark;
    std::vector<double> pf_positions;

    std::vector<timestamp> txn_dates;
    std::vector<std::int32_t> txn_sym_idx;
    std::vector<double> txn_amounts;
    std::vector<double> txn_prices;

    std::vector<std::int32_t> boot_draws;

    std::vector<double> br_port_ret;
    std::vector<double> br_bench_ret;
    std::vector<double> br_port_wt;
    std::vector<double> br_bench_wt;

    std::vector<double> style_returns;
    std::vector<double> ff5_factors;
    std::vector<double> pa_factor_returns;
    std::vector<double> pa_factor_loadings;

    std::vector<std::string> fa_assets;
    std::map<std::string, std::string> fa_groups;
    dataframe prices_df;
    fincore::factor_series f1_series;
    fincore::factor_series f2_series;
    fincore::prepare_factor_config prep_cfg;
    fincore::prepared_factor_data cached_prepared;
    fincore::factor_analysis_config fa_cfg;
    fincore::factor_analysis_model cached_fa_model;

    std::vector<fincore::pit_observation> pit_observations;
    std::vector<timestamp> pit_eval_dates;
    dataframe fm_ret_df;
    dataframe fm_exp_df;

    std::vector<std::string> pf_assets;
    dataframe pf_ret_df;
    dataframe pf_bench_df;
    dataframe pf_pos_df;
    dataframe txn_df;
    std::vector<fincore::portfolio_transaction> pf_txns;
    std::vector<std::vector<std::size_t>> boot_draw_vecs;

    std::vector<std::string> br_sector_names;
    std::vector<std::string_view> br_sector_views;
    dataframe br_pr_df;
    dataframe br_br_df;
    dataframe br_pw_df;
    dataframe br_bw_df;

    std::vector<std::string> style_asset_names;
    dataframe style_ret_df;
    dataframe ff5_df;

    dataframe pa_ret_df;
    dataframe pa_pos_df;
    dataframe pa_f_ret_df;
    dataframe pa_f_load_df;

    dataframe ef_ret_df;
};

template <typename T>
void read_vec(std::ifstream& in, std::vector<T>& out, std::size_t n) {
    out.resize(n);
    if (n > 0U) {
        in.read(reinterpret_cast<char*>(out.data()),
                static_cast<std::streamsize>(n * sizeof(T)));
        if (!in) {
            throw std::runtime_error("unexpected EOF reading binary fixture");
        }
    }
}

std::string pad_num(int idx, int width) {
    std::ostringstream oss;
    oss << std::setw(width) << std::setfill('0') << idx;
    return oss.str();
}

Fixture load_fixture(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot open fixture: " + path);
    }
    char magic[8]{};
    in.read(magic, 8);
    if (std::string_view(magic, 8) != "FCE2EV01") {
        throw std::runtime_error("invalid fixture magic");
    }
    std::int64_t hdr[12]{};
    in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
    Fixture fx;
    fx.n_fa_dates = hdr[0];
    fx.n_price_dates = hdr[1];
    fx.n_assets = hdr[2];
    fx.n_pit_obs = hdr[3];
    fx.n_pf_dates = hdr[4];
    fx.n_pf_assets = hdr[5];
    fx.n_txns = hdr[6];
    fx.n_boot_draws = hdr[7];
    fx.n_br_sectors = hdr[8];
    fx.n_style_assets = hdr[9];
    fx.n_pa_dates = hdr[10];
    fx.n_ef_dates = hdr[11];

    const auto u_fa_dates = static_cast<std::size_t>(fx.n_fa_dates);
    const auto u_price_dates = static_cast<std::size_t>(fx.n_price_dates);
    const auto u_assets = static_cast<std::size_t>(fx.n_assets);
    const auto u_pit_obs = static_cast<std::size_t>(fx.n_pit_obs);
    const auto u_pf_dates = static_cast<std::size_t>(fx.n_pf_dates);
    const auto u_pf_assets = static_cast<std::size_t>(fx.n_pf_assets);
    const auto u_txns = static_cast<std::size_t>(fx.n_txns);
    const auto u_boot_draws = static_cast<std::size_t>(fx.n_boot_draws);
    const auto u_br_sectors = static_cast<std::size_t>(fx.n_br_sectors);
    const auto u_style_assets = static_cast<std::size_t>(fx.n_style_assets);
    const auto u_pa_dates = static_cast<std::size_t>(fx.n_pa_dates);
    const auto u_ef_dates = static_cast<std::size_t>(fx.n_ef_dates);

    read_vec(in, fx.price_dates, u_price_dates);
    read_vec(in, fx.prices, u_price_dates * u_assets);
    read_vec(in, fx.factor1, u_fa_dates * u_assets);
    read_vec(in, fx.factor2, u_fa_dates * u_assets);

    read_vec(in, fx.pit_asset_idx, u_pit_obs);
    read_vec(in, fx.pit_as_of, u_pit_obs);
    read_vec(in, fx.pit_known_at, u_pit_obs);
    read_vec(in, fx.pit_effective_from, u_pit_obs);
    read_vec(in, fx.pit_value, u_pit_obs);
    read_vec(in, fx.pit_in_universe, u_pit_obs);

    const std::size_t u_fm_dates = u_fa_dates - 1U;
    read_vec(in, fx.fm_returns, u_fm_dates * u_assets);
    read_vec(in, fx.fm_exposures, u_fm_dates * u_assets);

    read_vec(in, fx.pf_dates, u_pf_dates);
    read_vec(in, fx.pf_returns, u_pf_dates);
    read_vec(in, fx.pf_benchmark, u_pf_dates);
    read_vec(in, fx.pf_positions, u_pf_dates * (u_pf_assets + 1U));

    read_vec(in, fx.txn_dates, u_txns);
    read_vec(in, fx.txn_sym_idx, u_txns);
    read_vec(in, fx.txn_amounts, u_txns);
    read_vec(in, fx.txn_prices, u_txns);

    read_vec(in, fx.boot_draws, u_boot_draws * u_pf_dates);

    read_vec(in, fx.br_port_ret, u_pf_dates * u_br_sectors);
    read_vec(in, fx.br_bench_ret, u_pf_dates * u_br_sectors);
    read_vec(in, fx.br_port_wt, u_pf_dates * u_br_sectors);
    read_vec(in, fx.br_bench_wt, u_pf_dates * u_br_sectors);

    read_vec(in, fx.style_returns, u_pf_dates * u_style_assets);
    read_vec(in, fx.ff5_factors, u_pf_dates * 5U);
    read_vec(in, fx.pa_factor_returns, u_pa_dates * 3U);
    read_vec(in, fx.pa_factor_loadings, u_pa_dates * u_pf_assets * 3U);

    fx.fa_assets.reserve(u_assets);
    for (std::size_t a = 0U; a < u_assets; ++a) {
        std::string name = "A" + pad_num(static_cast<int>(a), 3);
        fx.fa_assets.push_back(name);
        fx.fa_groups[name] = "G" + pad_num(static_cast<int>(a % 10U), 2);
    }

    fx.prices_df.load_index(std::vector<timestamp>(fx.price_dates));
    for (std::size_t a = 0U; a < u_assets; ++a) {
        std::vector<double> col(u_price_dates);
        for (std::size_t d = 0U; d < u_price_dates; ++d) {
            col[d] = fx.prices[d * u_assets + a];
        }
        fx.prices_df.load_column<double>(fx.fa_assets[a].c_str(), std::move(col),
                                         hmdf::nan_policy::dont_pad_with_nans);
    }

    const std::size_t total_fa_rows = u_fa_dates * u_assets;
    fx.f1_series.dates.resize(total_fa_rows);
    fx.f1_series.assets.resize(total_fa_rows);
    fx.f1_series.values = fx.factor1;
    for (std::size_t d = 0U; d < u_fa_dates; ++d) {
        for (std::size_t a = 0U; a < u_assets; ++a) {
            const std::size_t idx = d * u_assets + a;
            fx.f1_series.dates[idx] = fx.price_dates[d];
            fx.f1_series.assets[idx] = fx.fa_assets[a];
        }
    }
    fx.f2_series.dates = fx.f1_series.dates;
    fx.f2_series.assets = fx.f1_series.assets;
    fx.f2_series.values = fx.factor2;

    fx.prep_cfg.quantiles = 5;
    fx.prep_cfg.periods = {1, 5, 10};
    fx.prep_cfg.max_loss = 0.35;
    fx.prep_cfg.binning_by_group = true;
    fx.prep_cfg.grouping.group_by_asset = fx.fa_groups;

    fx.fa_cfg.long_short = true;
    fx.fa_cfg.group_neutral = true;
    fx.fa_cfg.by_group = true;
    fx.fa_cfg.turnover_periods = {1, 5};
    fx.fa_cfg.time_aggregation = {"M"};

    fx.cached_prepared =
        fincore::prepare_factor_data(fx.f1_series, fx.prices_df, fx.prep_cfg);
    fx.cached_fa_model =
        fincore::analyze_factor(fx.cached_prepared, fx.fa_cfg);

    fx.pit_observations.resize(u_pit_obs);
    for (std::size_t i = 0U; i < u_pit_obs; ++i) {
        fincore::pit_observation obs;
        obs.asset = fx.fa_assets[static_cast<std::size_t>(fx.pit_asset_idx[i])];
        obs.point.as_of = fx.pit_as_of[i];
        obs.point.known_at = fx.pit_known_at[i];
        obs.point.effective_from = fx.pit_effective_from[i];
        obs.point.value = fx.pit_value[i];
        obs.in_universe = (fx.pit_in_universe[i] != 0U);
        fx.pit_observations[i] = std::move(obs);
    }
    fx.pit_eval_dates.assign(
        fx.price_dates.begin(),
        fx.price_dates.begin() + static_cast<std::ptrdiff_t>(fx.n_fa_dates));

    std::vector<timestamp> fm_dates(
        fx.price_dates.begin() + 1,
        fx.price_dates.begin() + static_cast<std::ptrdiff_t>(fx.n_fa_dates));
    fx.fm_ret_df.load_index(std::vector<timestamp>(fm_dates));
    fx.fm_exp_df.load_index(std::move(fm_dates));
    for (std::size_t a = 0U; a < u_assets; ++a) {
        std::vector<double> rcol(u_fm_dates);
        std::vector<double> ecol(u_fm_dates);
        for (std::size_t d = 0U; d < u_fm_dates; ++d) {
            rcol[d] = fx.fm_returns[d * u_assets + a];
            ecol[d] = fx.fm_exposures[d * u_assets + a];
        }
        fx.fm_ret_df.load_column<double>(fx.fa_assets[a].c_str(), std::move(rcol),
                                         hmdf::nan_policy::dont_pad_with_nans);
        fx.fm_exp_df.load_column<double>(fx.fa_assets[a].c_str(), std::move(ecol),
                                         hmdf::nan_policy::dont_pad_with_nans);
    }

    for (std::size_t s = 0U; s < u_pf_assets; ++s) {
        fx.pf_assets.push_back("S" + pad_num(static_cast<int>(s), 2));
    }
    fx.pf_ret_df = fincore::make_series(fx.pf_dates, "returns", fx.pf_returns);
    fx.pf_bench_df =
        fincore::make_series(fx.pf_dates, "benchmark", fx.pf_benchmark);

    fx.pf_pos_df.load_index(std::vector<timestamp>(fx.pf_dates));
    const std::size_t n_pos_cols = u_pf_assets + 1U;
    for (std::size_t c = 0U; c < n_pos_cols; ++c) {
        std::vector<double> col(u_pf_dates);
        for (std::size_t d = 0U; d < u_pf_dates; ++d) {
            col[d] = fx.pf_positions[d * n_pos_cols + c];
        }
        const std::string cname =
            (c < u_pf_assets) ? fx.pf_assets[c] : std::string{"cash"};
        fx.pf_pos_df.load_column<double>(cname.c_str(), std::move(col),
                                         hmdf::nan_policy::dont_pad_with_nans);
    }

    fx.txn_df.load_index(std::vector<timestamp>(fx.txn_dates));
    std::vector<std::string> txn_syms(u_txns);
    fx.pf_txns.resize(u_txns);
    for (std::size_t i = 0U; i < u_txns; ++i) {
        const auto& sname =
            fx.pf_assets[static_cast<std::size_t>(fx.txn_sym_idx[i])];
        txn_syms[i] = sname;
        fx.pf_txns[i] = {fx.txn_dates[i], sname, fx.txn_amounts[i],
                         fx.txn_prices[i]};
    }
    fx.txn_df.load_column<std::string>("symbol", std::move(txn_syms),
                                       hmdf::nan_policy::dont_pad_with_nans);
    fx.txn_df.load_column<double>("amount", std::vector<double>(fx.txn_amounts),
                                  hmdf::nan_policy::dont_pad_with_nans);
    fx.txn_df.load_column<double>("price", std::vector<double>(fx.txn_prices),
                                  hmdf::nan_policy::dont_pad_with_nans);

    fx.boot_draw_vecs.resize(u_boot_draws);
    for (std::size_t b = 0U; b < u_boot_draws; ++b) {
        auto& row = fx.boot_draw_vecs[b];
        row.resize(u_pf_dates);
        for (std::size_t t = 0U; t < u_pf_dates; ++t) {
            row[t] = static_cast<std::size_t>(fx.boot_draws[b * u_pf_dates + t]);
        }
    }

    for (std::size_t s = 0U; s < u_br_sectors; ++s) {
        fx.br_sector_names.push_back("SEC" + std::to_string(s));
    }
    for (const auto& s : fx.br_sector_names) {
        fx.br_sector_views.push_back(s);
    }
    const auto load_br_df = [&](dataframe& df, const std::vector<double>& mat) {
        df.load_index(std::vector<timestamp>(fx.pf_dates));
        for (std::size_t s = 0U; s < u_br_sectors; ++s) {
            std::vector<double> col(u_pf_dates);
            for (std::size_t d = 0U; d < u_pf_dates; ++d) {
                col[d] = mat[d * u_br_sectors + s];
            }
            df.load_column<double>(fx.br_sector_names[s].c_str(),
                                   std::move(col),
                                   hmdf::nan_policy::dont_pad_with_nans);
        }
    };
    load_br_df(fx.br_pr_df, fx.br_port_ret);
    load_br_df(fx.br_br_df, fx.br_bench_ret);
    load_br_df(fx.br_pw_df, fx.br_port_wt);
    load_br_df(fx.br_bw_df, fx.br_bench_wt);

    fx.style_ret_df.load_index(std::vector<timestamp>(fx.pf_dates));
    for (std::size_t s = 0U; s < u_style_assets; ++s) {
        std::string sname = "ST" + pad_num(static_cast<int>(s), 2);
        fx.style_asset_names.push_back(sname);
        std::vector<double> col(u_pf_dates);
        for (std::size_t d = 0U; d < u_pf_dates; ++d) {
            col[d] = fx.style_returns[d * u_style_assets + s];
        }
        fx.style_ret_df.load_column<double>(
            sname.c_str(), std::move(col),
            hmdf::nan_policy::dont_pad_with_nans);
    }

    fx.ff5_df.load_index(std::vector<timestamp>(fx.pf_dates));
    constexpr std::array<const char*, 5> ff_names{"MKT", "SMB", "HML", "RMW",
                                                  "CMA"};
    for (std::size_t f = 0U; f < 5U; ++f) {
        std::vector<double> col(u_pf_dates);
        for (std::size_t d = 0U; d < u_pf_dates; ++d) {
            col[d] = fx.ff5_factors[d * 5U + f];
        }
        fx.ff5_df.load_column<double>(ff_names[f], std::move(col),
                                      hmdf::nan_policy::dont_pad_with_nans);
    }

    std::vector<timestamp> pa_dates(
        fx.pf_dates.begin(),
        fx.pf_dates.begin() + static_cast<std::ptrdiff_t>(fx.n_pa_dates));
    std::vector<double> pa_rets(
        fx.pf_returns.begin(),
        fx.pf_returns.begin() + static_cast<std::ptrdiff_t>(fx.n_pa_dates));
    fx.pa_ret_df = fincore::make_series(std::vector<timestamp>(pa_dates),
                                        "returns", std::move(pa_rets));
    fx.pa_pos_df.load_index(std::vector<timestamp>(pa_dates));
    for (std::size_t c = 0U; c < u_pf_assets; ++c) {
        std::vector<double> col(u_pa_dates);
        for (std::size_t d = 0U; d < u_pa_dates; ++d) {
            col[d] = std::abs(fx.pf_positions[d * n_pos_cols + c]);
        }
        fx.pa_pos_df.load_column<double>(fx.pf_assets[c].c_str(), std::move(col),
                                         hmdf::nan_policy::dont_pad_with_nans);
    }
    fx.pa_f_ret_df.load_index(std::vector<timestamp>(pa_dates));
    constexpr std::array<const char*, 3> pa_fnames{"F_MKT", "F_VAL", "F_MOM"};
    for (std::size_t f = 0U; f < 3U; ++f) {
        std::vector<double> col(u_pa_dates);
        for (std::size_t d = 0U; d < u_pa_dates; ++d) {
            col[d] = fx.pa_factor_returns[d * 3U + f];
        }
        fx.pa_f_ret_df.load_column<double>(pa_fnames[f], std::move(col),
                                           hmdf::nan_policy::dont_pad_with_nans);
    }
    const std::size_t n_load_rows = u_pa_dates * u_pf_assets;
    std::vector<timestamp> load_idx(n_load_rows);
    std::vector<std::string> load_syms(n_load_rows);
    std::vector<double> load_f0(n_load_rows);
    std::vector<double> load_f1(n_load_rows);
    std::vector<double> load_f2(n_load_rows);
    for (std::size_t d = 0U; d < u_pa_dates; ++d) {
        for (std::size_t s = 0U; s < u_pf_assets; ++s) {
            const std::size_t r = d * u_pf_assets + s;
            load_idx[r] = pa_dates[d];
            load_syms[r] = fx.pf_assets[s];
            load_f0[r] = fx.pa_factor_loadings[r * 3U + 0U];
            load_f1[r] = fx.pa_factor_loadings[r * 3U + 1U];
            load_f2[r] = fx.pa_factor_loadings[r * 3U + 2U];
        }
    }
    fx.pa_f_load_df.load_index(std::move(load_idx));
    fx.pa_f_load_df.load_column<std::string>(
        "symbol", std::move(load_syms), hmdf::nan_policy::dont_pad_with_nans);
    fx.pa_f_load_df.load_column<double>("F_MKT", std::move(load_f0),
                                        hmdf::nan_policy::dont_pad_with_nans);
    fx.pa_f_load_df.load_column<double>("F_VAL", std::move(load_f1),
                                        hmdf::nan_policy::dont_pad_with_nans);
    fx.pa_f_load_df.load_column<double>("F_MOM", std::move(load_f2),
                                        hmdf::nan_policy::dont_pad_with_nans);

    std::vector<timestamp> ef_dates(
        fx.pf_dates.begin(),
        fx.pf_dates.begin() + static_cast<std::ptrdiff_t>(fx.n_ef_dates));
    fx.ef_ret_df.load_index(std::move(ef_dates));
    for (std::size_t s = 0U; s < u_pf_assets; ++s) {
        std::vector<double> col(u_ef_dates);
        for (std::size_t d = 0U; d < u_ef_dates; ++d) {
            col[d] = fx.style_returns[d * u_style_assets + s];
        }
        fx.ef_ret_df.load_column<double>(fx.pf_assets[s].c_str(),
                                         std::move(col),
                                         hmdf::nan_policy::dont_pad_with_nans);
    }

    return fx;
}

std::string jnum(double v) {
    if (!std::isfinite(v)) {
        return "null";
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return buf;
}

std::string jstr(std::string_view s) {
    std::string out = "\"";
    for (const char raw_ch : s) {
        const auto c = static_cast<unsigned char>(raw_ch);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
    return out;
}

std::string jvec(std::span<const double> v) {
    std::string out = "[";
    for (std::size_t i = 0U; i < v.size(); ++i) {
        if (i != 0U) {
            out.push_back(',');
        }
        out += jnum(v[i]);
    }
    out.push_back(']');
    return out;
}

fincore::research_spec make_research_spec(const Fixture& fx,
                                          std::string preprocess,
                                          bool with_override) {
    fincore::research_spec spec;
    spec.targets = fx.fa_assets;
    spec.start = fx.price_dates.front();
    spec.end = fx.price_dates[static_cast<std::size_t>(fx.n_fa_dates - 1)];
    spec.periods = {1, 5};
    spec.quantiles = 5;
    spec.min_assets = 10;
    spec.min_quantile_assets = 1;
    spec.label = "close_to_close";
    spec.preprocess = std::move(preprocess);
    spec.max_loss = 1.0;
    spec.stability_lags = {1, 5};
    spec.groups = fx.fa_groups;
    if (with_override) {
        spec.direction_overrides["alpha_rev"] = -1;
    }
    return spec;
}

double run_case_once(const Fixture& fx, std::string_view case_name) {
    if (case_name == "bench_01_rolling_suite_2520d" ||
        case_name == "pf_rolling_suite_2520d") {
        auto r1 = fincore::roll_sharpe_ratio(fx.pf_ret_df, 252U);
        auto r2 = fincore::roll_annual_volatility(fx.pf_ret_df, 252U);
        auto r3 = fincore::roll_sortino_ratio(fx.pf_ret_df, 252U);
        auto r4 = fincore::roll_max_drawdown(fx.pf_ret_df, 252U);
        auto r5 =
            fincore::roll_up_down_capture(fx.pf_ret_df, fx.pf_bench_df, 252U);
        auto r6 = fincore::roll_alpha_beta(fx.pf_ret_df, fx.pf_bench_df, 252U);
        return static_cast<double>(r1.get_index().size() +
                                   r2.get_index().size() +
                                   r3.get_index().size() +
                                   r4.get_index().size() +
                                   r5.get_index().size() +
                                   r6.get_index().size());
    }
    if (case_name == "bench_01b_rolling_engine_2520d") {
        const fincore::rolling_engine eng(fx.pf_ret_df, fx.pf_bench_df, 252U,
                                          252.0);
        constexpr std::array<fincore::rolling_metric, 5> metrics{
            fincore::rolling_metric::mean_return,
            fincore::rolling_metric::volatility,
            fincore::rolling_metric::sharpe,
            fincore::rolling_metric::max_drawdown,
            fincore::rolling_metric::beta};
        auto out = eng.compute(metrics);
        return static_cast<double>(out.size());
    }
    if (case_name == "bench_02_perf_bootstrap_1000") {
        auto pb = fincore::perf_stats_bootstrap(fx.pf_ret_df, 1000U, 42ULL);
        return pb.front().summary.mean;
    }
    if (case_name == "bench_03_sim_bootstrap_summary_10k") {
        auto sb = fincore::bootstrap_summary(fx.pf_ret_df, 10000U, 0.05, 42ULL);
        return sb.sharpe_ratio.value;
    }
    if (case_name == "pf_bootstrap_and_sim_e2e") {
        auto pb = fincore::perf_stats_bootstrap(fx.pf_ret_df, 1000U, 42ULL);
        auto sb = fincore::bootstrap_summary(fx.pf_ret_df, 10000U, 0.05, 42ULL);
        return pb.front().summary.mean + sb.sharpe_ratio.value;
    }
    if (case_name == "bench_04_round_trips_20k" ||
        case_name == "pf_round_trips_20k") {
        auto rt = fincore::extract_round_trips(fx.txn_df);
        auto st = fincore::gen_round_trip_stats(rt);
        return st.pnl.values[0][0] + static_cast<double>(rt.get_index().size());
    }
    if (case_name == "bench_05_attribution_suite" ||
        case_name == "attribution_full_suite") {
        auto br = fincore::brinson_results(fx.br_pr_df, fx.br_br_df, fx.br_pw_df,
                                           fx.br_bw_df, fx.br_sector_views);
        auto bc = fincore::brinson_cumulative(
            fx.br_pr_df, fx.br_br_df, fx.br_pw_df, fx.br_bw_df,
            fx.br_sector_views);
        auto tilts = fincore::calculate_style_tilts(fx.style_ret_df, 252U);
        auto pbs = fincore::analyze_performance_by_style(fx.style_ret_df);
        fincore::FamaFrenchModel ff("5factor", 0.0001);
        auto ff_fit = ff.fit(fx.pf_ret_df, fx.ff5_df);
        auto ff_exp = ff.get_factor_exposures(fx.pf_ret_df, fx.ff5_df, 60U);
        auto pa = fincore::perf_attrib(fx.pa_ret_df, fx.pa_pos_df,
                                       fx.pa_f_ret_df, fx.pa_f_load_df, true);
        auto pa_st = fincore::create_perf_attrib_stats(pa);
        return bc.total + ff_fit.r_squared +
               pa_st.summary.at("Cumulative Specific Return") +
               static_cast<double>(br.get_index().size() +
                                   tilts.get_index().size() +
                                   pbs.get_index().size() +
                                   ff_exp.get_index().size());
    }
    if (case_name == "bench_06_risk_garch_evt_2520d") {
        auto g11 = fincore::fit_garch11(fx.pf_ret_df, false);
        auto gjr = fincore::fit_gjr_garch(fx.pf_ret_df);
        auto gpd = fincore::extreme_risk(fx.pf_ret_df, 0.05,
                                         fincore::evt_tail::lower,
                                         fincore::evt_model::gpd);
        auto gev = fincore::extreme_risk(fx.pf_ret_df, 0.05,
                                         fincore::evt_tail::lower,
                                         fincore::evt_model::gev);
        return g11.log_likelihood + gjr.log_likelihood + gpd.cvar + gev.cvar;
    }
    if (case_name == "bench_07_efficient_frontier_20a_25pts") {
        fincore::frontier_config fcfg;
        fcfg.n_points = 25U;
        fcfg.risk_free_rate = 0.0;
        fcfg.short_allowed = false;
        fcfg.max_weight = 1.0;
        fcfg.periods_per_year = 252.0;
        auto ef = fincore::efficient_frontier(fx.ef_ret_df, fcfg);
        return ef.max_sharpe_ratio + ef.min_variance.volatility;
    }
    if (case_name == "bench_07b_risk_parity_20a") {
        auto rp = fincore::risk_parity(fx.ef_ret_df);
        return rp.volatility + rp.weights.front() + rp.risk_contributions.front();
    }
    if (case_name == "risk_and_frontier_e2e") {
        auto g11 = fincore::fit_garch11(fx.pf_ret_df, false);
        auto gjr = fincore::fit_gjr_garch(fx.pf_ret_df);
        auto gpd = fincore::extreme_risk(fx.pf_ret_df, 0.05,
                                         fincore::evt_tail::lower,
                                         fincore::evt_model::gpd);
        auto gev = fincore::extreme_risk(fx.pf_ret_df, 0.05,
                                         fincore::evt_tail::lower,
                                         fincore::evt_model::gev);
        fincore::frontier_config fcfg;
        fcfg.n_points = 25U;
        fcfg.risk_free_rate = 0.0;
        fcfg.short_allowed = false;
        fcfg.max_weight = 1.0;
        fcfg.periods_per_year = 252.0;
        auto ef = fincore::efficient_frontier(fx.ef_ret_df, fcfg);
        return g11.log_likelihood + gjr.log_likelihood + gpd.cvar + gev.cvar +
               ef.max_sharpe_ratio;
    }
    if (case_name == "bench_08_pit_materialize_10k_252d" ||
        case_name == "pit_to_fama_macbeth_e2e") {
        auto mat = fincore::materialize_pit_factor(fx.pit_observations,
                                                   fx.pit_eval_dates);
        auto fm_iid = fincore::fama_macbeth(fx.fm_ret_df, fx.fm_exp_df);
        auto fm_nw = fincore::fama_macbeth(
            fx.fm_ret_df, fx.fm_exp_df,
            fincore::fama_macbeth_covariance::newey_west, 3);
        return static_cast<double>(mat.values.size()) + fm_iid.exposure.t_stat +
               fm_nw.exposure.t_stat;
    }
    if (case_name == "bench_09_factor_analyze_by_group_50k" ||
        case_name == "fa_full_e2e_50k") {
        auto prep = fincore::prepare_factor_data(fx.f1_series, fx.prices_df,
                                                 fx.prep_cfg);
        auto model = fincore::analyze_factor(prep, fx.fa_cfg);
        auto doc = fincore::build_factor_report(model);
        auto digest = doc.semantic_digest();
        auto html = fincore::render_html(
            doc, {"en", fincore::report_chart_backend::inline_svg});
        return static_cast<double>(html.size() + digest.size());
    }
    if (case_name == "fa_stage1_prepare_50k") {
        auto prep = fincore::prepare_factor_data(fx.f1_series, fx.prices_df,
                                                 fx.prep_cfg);
        return static_cast<double>(prep.rows.size()) +
               prep.loss_report.total_loss;
    }
    if (case_name == "fa_stage2_analyze_by_group_50k") {
        auto model = fincore::analyze_factor(fx.cached_prepared, fx.fa_cfg);
        return static_cast<double>(model.result_fingerprint.size()) +
               model.mean_information_coefficient.means.front();
    }
    if (case_name == "fa_stage3_report_html") {
        auto doc = fincore::build_factor_report(fx.cached_fa_model);
        auto digest = doc.semantic_digest();
        auto html = fincore::render_html(
            doc, {"en", fincore::report_chart_backend::inline_svg});
        return static_cast<double>(html.size() + digest.size());
    }
    if (case_name == "research_eval_2f_rank_50k" ||
        case_name == "research_eval_2f_zscore_50k") {
        const bool zscore = (case_name == "research_eval_2f_zscore_50k");
        auto spec = make_research_spec(
            fx, zscore ? "cross_section_zscore" : "cross_section_rank",
            zscore);
        auto spec_no_ovr = spec;
        spec_no_ovr.direction_overrides.clear();
        auto d0 = fincore::evaluate_factor_research_detailed(
            "alpha_mom", fx.f1_series, fx.prices_df, spec_no_ovr);
        auto d1 = fincore::evaluate_factor_research_detailed(
            "alpha_rev", fx.f2_series, fx.prices_df, spec);
        auto p0 =
            fincore::detail::research_panel_for_benchmark(fx.f1_series,
                                                          spec_no_ovr);
        auto f2_adj = fx.f2_series;
        if (zscore) {
            for (double& v : f2_adj.values) {
                v = -v;
            }
        }
        auto p1 =
            fincore::detail::research_panel_for_benchmark(f2_adj, spec_no_ovr);
        std::vector<fincore::research_factor_panel> rpanels{
            {"alpha_mom", std::move(p0)}, {"alpha_rev", std::move(p1)}};
        auto corrs =
            fincore::research_factor_correlations(rpanels, spec.min_assets);
        return corrs.front().mean_correlation +
               d0.ic_summary.front().mean_ic + d1.ic_summary.front().mean_ic;
    }
    if (case_name == "pf_report_html_2520d_20ktxn") {
        auto doc = fincore::build_portfolio_report(
            fx.pf_ret_df, &fx.pf_bench_df, "Portfolio Report", &fx.pf_pos_df,
            63U, fx.pf_txns);
        auto digest = doc.semantic_digest();
        auto html = fincore::render_html(
            doc, {"en", fincore::report_chart_backend::inline_svg});
        return static_cast<double>(html.size() + digest.size());
    }
    if (case_name == "pf_full_e2e_no_bootstrap") {
        auto r1 = fincore::roll_sharpe_ratio(fx.pf_ret_df, 252U);
        auto r2 = fincore::roll_annual_volatility(fx.pf_ret_df, 252U);
        auto r3 = fincore::roll_sortino_ratio(fx.pf_ret_df, 252U);
        auto r4 = fincore::roll_max_drawdown(fx.pf_ret_df, 252U);
        auto r5 =
            fincore::roll_up_down_capture(fx.pf_ret_df, fx.pf_bench_df, 252U);
        auto r6 = fincore::roll_alpha_beta(fx.pf_ret_df, fx.pf_bench_df, 252U);
        auto rt = fincore::extract_round_trips(fx.txn_df);
        auto st = fincore::gen_round_trip_stats(rt);
        auto doc = fincore::build_portfolio_report(
            fx.pf_ret_df, &fx.pf_bench_df, "Portfolio Report", &fx.pf_pos_df,
            63U, fx.pf_txns);
        auto digest = doc.semantic_digest();
        auto html = fincore::render_html(
            doc, {"en", fincore::report_chart_backend::inline_svg});
        return st.pnl.values[0][0] +
               static_cast<double>(html.size() + digest.size() +
                                   r1.get_index().size() +
                                   r2.get_index().size() +
                                   r3.get_index().size() +
                                   r4.get_index().size() +
                                   r5.get_index().size() +
                                   r6.get_index().size());
    }
    throw std::invalid_argument("unknown benchmark case: " +
                                std::string{case_name});
}

void write_verify_json(const Fixture& fx, const std::string& out_path) {
    std::ostringstream js;
    js << "{\n";

    const auto prep =
        fincore::prepare_factor_data(fx.f1_series, fx.prices_df, fx.prep_cfg);
    const auto model = fincore::analyze_factor(prep, fx.fa_cfg);
    const auto fa_doc = fincore::build_factor_report(model);
    const auto fa_digest = fa_doc.semantic_digest();
    const auto fa_digest2 = fa_doc.semantic_digest();
    const auto fa_html = fincore::render_html(
        fa_doc, {"en", fincore::report_chart_backend::inline_svg});

    js << "  \"fa\": {\n";
    js << "    \"rows\": " << prep.rows.size() << ",\n";
    js << "    \"input_count\": " << prep.loss_report.input_count << ",\n";
    js << "    \"finite_factor_count\": "
       << prep.loss_report.finite_factor_count << ",\n";
    js << "    \"forward_returns_count\": "
       << prep.loss_report.forward_returns_count << ",\n";
    js << "    \"binning_count\": " << prep.loss_report.binning_count << ",\n";
    js << "    \"total_loss\": " << jnum(prep.loss_report.total_loss) << ",\n";
    std::vector<double> q_counts;
    std::vector<double> q_means;
    for (const auto& qs : model.quantile_statistics) {
        q_counts.push_back(static_cast<double>(qs.count));
        q_means.push_back(qs.mean);
    }
    js << "    \"quantile_counts\": " << jvec(q_counts) << ",\n";
    js << "    \"quantile_means\": " << jvec(q_means) << ",\n";
    js << "    \"mean_ic\": " << jvec(model.mean_information_coefficient.means)
       << ",\n";
    js << "    \"ic_values\": " << jvec(model.information_coefficient.values)
       << ",\n";
    js << "    \"factor_returns\": " << jvec(model.factor_returns.values)
       << ",\n";
    js << "    \"quantile_return_means\": "
       << jvec(model.mean_returns_by_quantile.means) << ",\n";
    std::vector<double> spreads;
    std::vector<double> alphas;
    std::vector<double> betas;
    for (const auto& s : model.mean_return_spread) {
        spreads.push_back(s.spread);
    }
    for (const auto& ab : model.alpha_beta) {
        alphas.push_back(ab.annual_alpha);
        betas.push_back(ab.beta);
    }
    js << "    \"spreads\": " << jvec(spreads) << ",\n";
    js << "    \"annual_alphas\": " << jvec(alphas) << ",\n";
    js << "    \"betas\": " << jvec(betas) << ",\n";
    std::vector<double> to_means;
    for (const auto& ts : model.quantile_turnover) {
        double sum = 0.0;
        std::size_t cnt = 0U;
        for (double v : ts.values.values) {
            if (std::isfinite(v)) {
                sum += v;
                ++cnt;
            }
        }
        to_means.push_back(cnt != 0U ? sum / static_cast<double>(cnt)
                                     : std::numeric_limits<double>::quiet_NaN());
    }
    js << "    \"turnover_means\": " << jvec(to_means) << ",\n";
    std::vector<double> ac_means;
    for (const auto& ac : model.rank_autocorrelation) {
        double sum = 0.0;
        std::size_t cnt = 0U;
        for (double v : ac.values.values) {
            if (std::isfinite(v)) {
                sum += v;
                ++cnt;
            }
        }
        ac_means.push_back(cnt != 0U ? sum / static_cast<double>(cnt)
                                     : std::numeric_limits<double>::quiet_NaN());
    }
    js << "    \"autocorr_means\": " << jvec(ac_means) << ",\n";
    std::vector<double> grp_mean_ic;
    for (const auto& gs : model.group_snapshots) {
        for (double v : gs.mean_information_coefficient.means) {
            grp_mean_ic.push_back(v);
        }
    }
    js << "    \"group_snapshot_mean_ic\": " << jvec(grp_mean_ic) << ",\n";
    js << "    \"fingerprint\": " << jstr(model.result_fingerprint) << ",\n";
    js << "    \"report_digest\": " << jstr(fa_digest) << ",\n";
    js << "    \"report_digest_repeatable\": "
       << (fa_digest == fa_digest2 ? "true" : "false") << ",\n";
    js << "    \"html_len\": " << fa_html.size() << "\n";
    js << "  },\n";

    const auto dump_detailed_pair = [&](std::string preprocess, bool with_ovr) {
        auto spec = make_research_spec(fx, std::move(preprocess), with_ovr);
        auto spec_no_ovr = spec;
        spec_no_ovr.direction_overrides.clear();
        const auto d0 = fincore::evaluate_factor_research_detailed(
            "alpha_mom", fx.f1_series, fx.prices_df, spec_no_ovr);
        const auto d1 = fincore::evaluate_factor_research_detailed(
            "alpha_rev", fx.f2_series, fx.prices_df, spec);
        auto p0 =
            fincore::detail::research_panel_for_benchmark(fx.f1_series,
                                                          spec_no_ovr);
        auto f2_adj = fx.f2_series;
        if (with_ovr) {
            for (double& v : f2_adj.values) {
                v = -v;
            }
        }
        auto p1 =
            fincore::detail::research_panel_for_benchmark(f2_adj, spec_no_ovr);
        std::vector<fincore::research_factor_panel> rpanels{
            {"alpha_mom", std::move(p0)}, {"alpha_rev", std::move(p1)}};
        const auto corrs =
            fincore::research_factor_correlations(rpanels, spec.min_assets);

        std::vector<double> tbl_mean_ic;
        std::vector<double> tbl_icir;
        std::vector<double> tbl_mean_rank_ic;
        std::vector<double> tbl_stab;
        std::vector<double> cmp_diff;
        for (const auto* dr : {&d0, &d1}) {
            for (const auto& row : dr->ic_summary) {
                tbl_mean_ic.push_back(row.mean_ic);
                tbl_icir.push_back(row.icir);
                tbl_mean_rank_ic.push_back(row.mean_rank_ic);
            }
            for (const auto& srow : dr->stability) {
                tbl_stab.push_back(srow.mean_rank_autocorrelation);
            }
        }
        for (std::size_t p = 0U; p < d0.ic_summary.size(); ++p) {
            cmp_diff.push_back(d0.ic_summary[p].mean_ic -
                               d1.ic_summary[p].mean_ic);
            cmp_diff.push_back(d0.ic_summary[p].icir - d1.ic_summary[p].icir);
        }
        const std::string status =
            (d0.status == "OK" && d1.status == "OK") ? "OK" : "PARTIAL";
        std::ostringstream s;
        s << "{\n";
        s << "      \"status\": " << jstr(status) << ",\n";
        s << "      \"signal_rows\": " << (d0.signals.size() + d1.signals.size())
          << ",\n";
        s << "      \"corr_mean\": " << jnum(corrs.at(0).mean_correlation)
          << ",\n";
        s << "      \"corr_std\": " << jnum(corrs.at(0).std_correlation)
          << ",\n";
        s << "      \"corr_n\": " << corrs.at(0).n_dates << ",\n";
        s << "      \"tbl_mean_ic\": " << jvec(tbl_mean_ic) << ",\n";
        s << "      \"tbl_icir\": " << jvec(tbl_icir) << ",\n";
        s << "      \"tbl_mean_rank_ic\": " << jvec(tbl_mean_rank_ic) << ",\n";
        s << "      \"tbl_stab\": " << jvec(tbl_stab) << ",\n";
        s << "      \"cmp_diff\": " << jvec(cmp_diff) << "\n";
        s << "    }";
        return s.str();
    };
    js << "  \"research_rank\": " << dump_detailed_pair("cross_section_rank", false)
       << ",\n";
    js << "  \"research_zscore\": "
       << dump_detailed_pair("cross_section_zscore", true) << ",\n";

    const auto pit_mat = fincore::materialize_pit_factor(fx.pit_observations,
                                                         fx.pit_eval_dates);
    const auto fm_iid = fincore::fama_macbeth(fx.fm_ret_df, fx.fm_exp_df);
    const auto fm_nw = fincore::fama_macbeth(
        fx.fm_ret_df, fx.fm_exp_df,
        fincore::fama_macbeth_covariance::newey_west, 3);
    js << "  \"pit_fm\": {\n";
    js << "    \"pit_rows\": " << pit_mat.values.size() << ",\n";
    js << "    \"pit_values\": " << jvec(pit_mat.values) << ",\n";
    js << "    \"fm_iid\": [" << jnum(fm_iid.intercept.mean) << ","
       << jnum(fm_iid.intercept.std_error) << ","
       << jnum(fm_iid.intercept.t_stat) << "," << jnum(fm_iid.exposure.mean)
       << "," << jnum(fm_iid.exposure.std_error) << ","
       << jnum(fm_iid.exposure.t_stat) << "],\n";
    js << "    \"fm_nw3\": [" << jnum(fm_nw.intercept.mean) << ","
       << jnum(fm_nw.intercept.std_error) << "," << jnum(fm_nw.intercept.t_stat)
       << "," << jnum(fm_nw.exposure.mean) << ","
       << jnum(fm_nw.exposure.std_error) << "," << jnum(fm_nw.exposure.t_stat)
       << "]\n";
    js << "  },\n";

    const auto r_sharpe = fincore::roll_sharpe_ratio(fx.pf_ret_df, 252U);
    const auto r_vol = fincore::roll_annual_volatility(fx.pf_ret_df, 252U);
    const auto r_sort = fincore::roll_sortino_ratio(fx.pf_ret_df, 252U);
    const auto r_mdd = fincore::roll_max_drawdown(fx.pf_ret_df, 252U);
    const auto r_ud =
        fincore::roll_up_down_capture(fx.pf_ret_df, fx.pf_bench_df, 252U);
    const auto r_ab =
        fincore::roll_alpha_beta(fx.pf_ret_df, fx.pf_bench_df, 252U);

    const auto rt = fincore::extract_round_trips(fx.txn_df);
    const auto rt_st = fincore::gen_round_trip_stats(rt);

    const auto pf_doc = fincore::build_portfolio_report(
        fx.pf_ret_df, &fx.pf_bench_df, "Portfolio Report", &fx.pf_pos_df, 63U,
        fx.pf_txns);
    const auto pf_digest = pf_doc.semantic_digest();
    const auto pf_html = fincore::render_html(
        pf_doc, {"en", fincore::report_chart_backend::inline_svg});

    js << "  \"portfolio\": {\n";
    js << "    \"roll_sharpe\": "
       << jvec(fincore::require_double_column(r_sharpe, "returns")) << ",\n";
    js << "    \"roll_vol\": "
       << jvec(fincore::require_double_column(r_vol, "returns")) << ",\n";
    js << "    \"roll_sortino\": "
       << jvec(fincore::require_double_column(r_sort, "returns")) << ",\n";
    js << "    \"roll_mdd\": "
       << jvec(fincore::require_double_column(r_mdd, "returns")) << ",\n";
    js << "    \"roll_ud\": "
       << jvec(fincore::require_double_column(r_ud, "returns")) << ",\n";
    js << "    \"roll_alpha\": "
       << jvec(fincore::require_double_column(r_ab, "alpha")) << ",\n";
    js << "    \"roll_beta\": "
       << jvec(fincore::require_double_column(r_ab, "beta")) << ",\n";
    js << "    \"rt_count\": " << rt.get_index().size() << ",\n";
    js << "    \"rt_pnl\": "
       << jvec(fincore::require_double_column(rt, "pnl")) << ",\n";
    js << "    \"rt_returns\": "
       << jvec(fincore::require_double_column(rt, "rt_returns")) << ",\n";
    js << "    \"rt_pnl_all\": " << jvec(rt_st.pnl.values.at(0)) << ",\n";
    js << "    \"rt_summary_all\": " << jvec(rt_st.summary.values.at(0))
       << ",\n";
    js << "    \"rt_duration_all\": " << jvec(rt_st.duration.values.at(0))
       << ",\n";
    js << "    \"rt_returns_all\": " << jvec(rt_st.returns.values.at(0))
       << ",\n";
    js << "    \"report_metrics\": {\n";
    bool first_m = true;
    for (const auto& sec : pf_doc.sections) {
        for (const auto& m : sec.metrics) {
            if (!first_m) {
                js << ",\n";
            }
            first_m = false;
            js << "      " << jstr(sec.key + "." + m.key) << ": "
               << (m.number.has_value() ? jnum(*m.number) : "null");
        }
    }
    js << "\n    },\n";
    std::vector<double> dd_net;
    for (const auto& row : pf_doc.section("performance").tables.at(0).rows) {
        dd_net.push_back(row.at(1).number);
    }
    js << "    \"top_drawdowns_pct\": " << jvec(dd_net) << ",\n";
    js << "    \"pf_digest\": " << jstr(pf_digest) << ",\n";
    js << "    \"pf_html_len\": " << pf_html.size() << "\n";
    js << "  },\n";

    const auto pb_exact =
        fincore::perf_stats_bootstrap(fx.pf_ret_df, fx.boot_draw_vecs);
    const auto bd_sharpe_exact = fincore::bootstrap_distribution(
        fx.pf_ret_df, fx.boot_draw_vecs,
        fincore::bootstrap_statistic::sharpe_ratio);
    const auto sb_seeded =
        fincore::bootstrap_summary(fx.pf_ret_df, 10000U, 0.05, 42ULL);
    const auto sb_seeded_repeat =
        fincore::bootstrap_summary(fx.pf_ret_df, 10000U, 0.05, 42ULL);
    const auto ci_sharpe_seeded = fincore::bootstrap_confidence_interval(
        fx.pf_ret_df, 10000U, 0.05, fincore::bootstrap_statistic::sharpe_ratio,
        42ULL);
    const bool seeded_repeatable_bit_identical =
        (sb_seeded.sharpe_ratio.standard_error ==
             sb_seeded_repeat.sharpe_ratio.standard_error &&
         sb_seeded.sharpe_ratio.confidence_interval.lower ==
             sb_seeded_repeat.sharpe_ratio.confidence_interval.lower &&
         sb_seeded.sharpe_ratio.confidence_interval.upper ==
             sb_seeded_repeat.sharpe_ratio.confidence_interval.upper);
    const double seeded_vs_single_ci_diff = std::max(
        std::abs(sb_seeded.sharpe_ratio.confidence_interval.lower -
                 ci_sharpe_seeded.lower),
        std::abs(sb_seeded.sharpe_ratio.confidence_interval.upper -
                 ci_sharpe_seeded.upper));
    js << "  \"bootstrap\": {\n";
    js << "    \"exact_means\": {\n";
    for (std::size_t i = 0U; i < pb_exact.size(); ++i) {
        if (i != 0U) {
            js << ",\n";
        }
        js << "      " << jstr(pb_exact[i].name) << ": "
           << jnum(pb_exact[i].summary.mean);
    }
    js << "\n    },\n";
    js << "    \"exact_sim_sharpe\": "
       << jvec(fincore::require_double_column(bd_sharpe_exact, "bootstrap"))
       << ",\n";
    js << "    \"seeded_values\": [" << jnum(sb_seeded.mean.value) << ","
       << jnum(sb_seeded.sample_standard_deviation.value) << ","
       << jnum(sb_seeded.sharpe_ratio.value) << ","
       << jnum(sb_seeded.sortino_ratio.value) << "],\n";
    js << "    \"seeded_sharpe_se\": "
       << jnum(sb_seeded.sharpe_ratio.standard_error) << ",\n";
    js << "    \"seeded_repeatable_bit_identical\": "
       << (seeded_repeatable_bit_identical ? "true" : "false") << ",\n";
    js << "    \"seeded_vs_single_ci_diff\": "
       << jnum(seeded_vs_single_ci_diff) << ",\n";
    js << "    \"seeded_sharpe_ci\": ["
       << jnum(sb_seeded.sharpe_ratio.confidence_interval.lower) << ","
       << jnum(sb_seeded.sharpe_ratio.confidence_interval.upper) << "]\n";
    js << "  },\n";

    const auto br_res = fincore::brinson_results(
        fx.br_pr_df, fx.br_br_df, fx.br_pw_df, fx.br_bw_df, fx.br_sector_views);
    const auto br_cum = fincore::brinson_cumulative(
        fx.br_pr_df, fx.br_br_df, fx.br_pw_df, fx.br_bw_df, fx.br_sector_views);
    const auto tilts = fincore::calculate_style_tilts(fx.style_ret_df, 252U);
    const auto pbs = fincore::analyze_performance_by_style(fx.style_ret_df);
    fincore::FamaFrenchModel ff("5factor", 0.0001);
    const auto ff_fit = ff.fit(fx.pf_ret_df, fx.ff5_df);
    const auto ff_exp = ff.get_factor_exposures(fx.pf_ret_df, fx.ff5_df, 60U);
    const auto ff_dec = ff.attribution_decomposition(fx.pf_ret_df, fx.ff5_df);
    const auto pa = fincore::perf_attrib(fx.pa_ret_df, fx.pa_pos_df,
                                         fx.pa_f_ret_df, fx.pa_f_load_df, true);
    const auto pa_st = fincore::create_perf_attrib_stats(pa);

    std::vector<double> tilt_col_sums;
    for (const auto& info : tilts.get_columns_info<double>()) {
        const auto& col = tilts.get_column<double>(std::get<0>(info).c_str());
        double s = 0.0;
        for (double v : col) {
            s += v;
        }
        tilt_col_sums.push_back(s);
    }
    std::vector<double> pbs_col_means;
    for (const char* cname :
         {"equal_weight_return", "winner_return", "loser_return",
          "value_return", "growth_return", "high_return", "low_return"}) {
        const auto& col = pbs.get_column<double>(cname);
        double s = 0.0;
        for (double v : col) {
            s += v;
        }
        pbs_col_means.push_back(s / static_cast<double>(col.size()));
    }

    js << "  \"attribution\": {\n";
    js << "    \"br_alloc\": "
       << jvec(fincore::require_double_column(br_res, "allocation")) << ",\n";
    js << "    \"br_sel\": "
       << jvec(fincore::require_double_column(br_res, "selection")) << ",\n";
    js << "    \"br_inter\": "
       << jvec(fincore::require_double_column(br_res, "interaction")) << ",\n";
    js << "    \"br_total\": "
       << jvec(fincore::require_double_column(br_res, "total")) << ",\n";
    js << "    \"br_cum\": [" << jnum(br_cum.allocation) << ","
       << jnum(br_cum.selection) << "," << jnum(br_cum.interaction) << ","
       << jnum(br_cum.total) << "," << jnum(br_cum.portfolio_cumulative) << ","
       << jnum(br_cum.benchmark_cumulative) << "],\n";
    js << "    \"tilt_rows\": " << tilts.get_index().size() << ",\n";
    js << "    \"tilt_col_sums\": " << jvec(tilt_col_sums) << ",\n";
    js << "    \"pbs_col_means\": " << jvec(pbs_col_means) << ",\n";
    js << "    \"ff_alpha\": " << jnum(ff_fit.alpha) << ",\n";
    js << "    \"ff_r2\": " << jnum(ff_fit.r_squared) << ",\n";
    js << "    \"ff_betas\": [" << jnum(ff_fit.betas.at("MKT")) << ","
       << jnum(ff_fit.betas.at("SMB")) << "," << jnum(ff_fit.betas.at("HML"))
       << "," << jnum(ff_fit.betas.at("RMW")) << ","
       << jnum(ff_fit.betas.at("CMA")) << "],\n";
    js << "    \"ff_exp_mkt\": "
       << jvec(fincore::require_double_column(ff_exp, "MKT")) << ",\n";
    js << "    \"ff_decomp_specific\": " << jnum(ff_dec.at("specific_return"))
       << ",\n";
    js << "    \"pa_common\": "
       << jvec(fincore::require_double_column(pa.attribution, "common_returns"))
       << ",\n";
    js << "    \"pa_specific\": "
       << jvec(fincore::require_double_column(pa.attribution,
                                              "specific_returns"))
       << ",\n";
    js << "    \"pa_tilt\": "
       << jvec(fincore::require_double_column(pa.attribution, "tilt_returns"))
       << ",\n";
    js << "    \"pa_timing\": "
       << jvec(fincore::require_double_column(pa.attribution, "timing_returns"))
       << ",\n";
    js << "    \"pa_summary\": ["
       << jnum(pa_st.summary.at("Annualized Specific Return")) << ","
       << jnum(pa_st.summary.at("Annualized Common Return")) << ","
       << jnum(pa_st.summary.at("Annualized Total Return")) << ","
       << jnum(pa_st.summary.at("Specific Sharpe Ratio")) << ","
       << jnum(pa_st.summary.at("Cumulative Specific Return")) << ","
       << jnum(pa_st.summary.at("Cumulative Common Return")) << ","
       << jnum(pa_st.summary.at("Total Returns")) << "]\n";
    js << "  },\n";

    const auto g11 = fincore::fit_garch11(fx.pf_ret_df, false);
    const auto g11_fc = fincore::forecast_garch11(g11, 5U);
    const auto gjr = fincore::fit_gjr_garch(fx.pf_ret_df);
    const auto gjr_fc = fincore::forecast_gjr_garch(gjr, 5U);
    const double fixed_ll =
        fincore::garch11_log_likelihood(fx.pf_returns, 2e-6, 0.08, 0.89);
    const auto gpd = fincore::extreme_risk(
        fx.pf_ret_df, 0.05, fincore::evt_tail::lower, fincore::evt_model::gpd);
    const auto gev = fincore::extreme_risk(
        fx.pf_ret_df, 0.05, fincore::evt_tail::lower, fincore::evt_model::gev);
    fincore::frontier_config fcfg;
    fcfg.n_points = 25U;
    fcfg.risk_free_rate = 0.0;
    fcfg.short_allowed = false;
    fcfg.max_weight = 1.0;
    fcfg.periods_per_year = 252.0;
    const auto ef = fincore::efficient_frontier(fx.ef_ret_df, fcfg);
    const auto rp = fincore::risk_parity(fx.ef_ret_df);

    js << "  \"risk_frontier\": {\n";
    js << "    \"fixed_garch_ll\": " << jnum(fixed_ll) << ",\n";
    js << "    \"g11_ll\": " << jnum(g11.log_likelihood) << ",\n";
    js << "    \"g11_params\": [" << jnum(g11.params.omega) << ","
       << jnum(g11.params.alpha) << "," << jnum(g11.params.beta) << "],\n";
    js << "    \"g11_fc\": " << jvec(g11_fc) << ",\n";
    js << "    \"gjr_ll\": " << jnum(gjr.log_likelihood) << ",\n";
    js << "    \"gjr_params\": [" << jnum(gjr.params.omega) << ","
       << jnum(gjr.params.alpha) << "," << jnum(gjr.params.gamma) << ","
       << jnum(gjr.params.beta) << "],\n";
    js << "    \"gjr_fc\": " << jvec(gjr_fc) << ",\n";
    js << "    \"gpd\": [" << jnum(gpd.var) << "," << jnum(gpd.cvar) << ","
       << jnum(gpd.tail_index) << "," << jnum(gpd.threshold) << ","
       << gpd.n_exceedances << "],\n";
    js << "    \"gev\": [" << jnum(gev.var) << "," << jnum(gev.cvar) << ","
       << jnum(gev.tail_index) << "," << gev.n_blocks.value_or(0U) << "],\n";
    js << "    \"ef_returns\": " << jvec(ef.frontier_returns) << ",\n";
    js << "    \"ef_vols\": " << jvec(ef.frontier_volatilities) << ",\n";
    js << "    \"ef_min_var\": [" << jnum(ef.min_variance.expected_return)
       << "," << jnum(ef.min_variance.volatility) << "],\n";
    js << "    \"ef_max_sharpe\": [" << jnum(ef.max_sharpe.expected_return)
       << "," << jnum(ef.max_sharpe.volatility) << ","
       << jnum(ef.max_sharpe_ratio) << "],\n";
    js << "    \"rp_weights\": " << jvec(rp.weights) << ",\n";
    js << "    \"rp_rc\": " << jvec(rp.risk_contributions) << ",\n";
    js << "    \"rp_vol\": " << jnum(rp.volatility) << "\n";
    js << "  }\n";

    js << "}\n";

    std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("cannot write verify output: " + out_path);
    }
    const auto str = js.str();
    out.write(str.data(), static_cast<std::streamsize>(str.size()));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::string fixture_path;
        std::string verify_out;
        bool interactive = false;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg{argv[i]};
            if (arg == "--fixture" && i + 1 < argc) {
                fixture_path = argv[++i];
            } else if (arg == "--verify-out" && i + 1 < argc) {
                verify_out = argv[++i];
            } else if (arg == "--interactive") {
                interactive = true;
            }
        }
        if (fixture_path.empty()) {
            throw std::invalid_argument("--fixture required");
        }
        Fixture fx = load_fixture(fixture_path);
        if (!verify_out.empty()) {
            write_verify_json(fx, verify_out);
        }
        if (interactive) {
            std::cout << "READY" << std::endl;
            std::string line;
            volatile double sink = 0.0;
            while (std::getline(std::cin, line)) {
                if (line == "QUIT" || line.empty()) {
                    break;
                }
                if (line.rfind("RUN ", 0) == 0U) {
                    const std::string cname = line.substr(4U);
                    const auto t0 = std::chrono::steady_clock::now();
                    const double val = run_case_once(fx, cname);
                    const auto t1 = std::chrono::steady_clock::now();
                    sink = sink + val;
                    const double ms =
                        std::chrono::duration<double, std::milli>(t1 - t0)
                            .count();
                    std::cout << "{\"case\":" << jstr(cname)
                              << ",\"ms\":" << jnum(ms)
                              << ",\"sink\":" << jnum(val) << "}" << std::endl;
                }
            }
            if (sink == -1.23456789e300) {
                std::cerr << sink;
            }
        }
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "fincore_e2e_benchmark error: " << ex.what() << std::endl;
        return 1;
    }
}
