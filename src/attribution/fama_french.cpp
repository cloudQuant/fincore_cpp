#include <fincore/attribution/fama_french.hpp>

#include <fincore/attribution/factor_regression.hpp>
#include <fincore/error.hpp>
#include <fincore/errors.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <typeindex>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fincore {
namespace {

std::vector<std::string> double_columns(const dataframe& frame) {
    std::vector<std::string> names;
    for (const auto& info : frame.get_columns_info<double>()) {
        if (std::get<2>(info) == typeid(double)) {
            names.emplace_back(std::get<0>(info).c_str());
        }
    }
    return names;
}

double population_variance(const std::span<const double> values,
                           const double shift) {
    if (values.empty()) {
        return std::nan("");
    }
    double mean = 0.0;
    for (const double value : values) {
        mean += value - shift;
    }
    mean /= static_cast<double>(values.size());
    double variance = 0.0;
    for (const double value : values) {
        const double delta = (value - shift) - mean;
        variance += delta * delta;
    }
    return variance / static_cast<double>(values.size());
}

double population_std(const std::span<const double> values) {
    const double variance = population_variance(values, 0.0);
    return variance > 0.0 ? std::sqrt(variance) : 0.0;
}

void validate_provider_frame(const dataframe& frame,
                             const std::string_view context) {
    if (frame.get_index().empty()) {
        throw fincore_error{validation_error(
            std::string(context) + " must return a non-empty dataframe")};
    }
    const auto columns = frame.get_columns_info<double, int, std::string,
                                                bool>();
    if (columns.empty()) {
        throw fincore_error{validation_error(
            std::string(context) + " must return at least one column")};
    }
}

std::string first_double_column(const dataframe& frame,
                                const std::string_view context) {
    const auto columns = frame.get_columns_info<double>();
    if (columns.empty()) {
        throw fincore_error{validation_error(
            std::string(context) + " must contain a double column")};
    }
    return std::string{std::get<0>(columns.front()).c_str()};
}

dataframe excess_returns_frame(const dataframe& returns,
                               const std::vector<timestamp>& target_index,
                               const std::string_view column,
                               const double risk_free_rate) {
    const auto values = require_double_column(returns, column);
    std::vector<double> excess;
    excess.reserve(values.size());
    for (const double value : values) {
        excess.push_back(value - risk_free_rate);
    }
    return make_series(std::vector<timestamp>{target_index.begin(),
                                              target_index.end()},
                       column, std::move(excess));
}

dataframe slice_frame(const dataframe& frame, const std::size_t begin,
                      const std::size_t end,
                      const std::span<const std::string_view> columns,
                      const double shift = 0.0) {
    const auto& index = frame.get_index();
    dataframe sliced;
    sliced.load_index(
        std::vector<timestamp>{index.begin() + static_cast<std::ptrdiff_t>(begin),
                               index.begin() + static_cast<std::ptrdiff_t>(end)});
    for (const std::string_view name : columns) {
        const auto& values =
            frame.get_column<double>(std::string{name}.c_str());
        std::vector<double> window_values;
        window_values.reserve(end - begin);
        for (std::size_t row = begin; row < end; ++row) {
            window_values.push_back(values[row] - shift);
        }
        sliced.load_column<double>(
            std::string{name}.c_str(), std::move(window_values),
            hmdf::nan_policy::dont_pad_with_nans);
    }
    return sliced;
}

double column_mean(const dataframe& frame, const std::string_view column) {
    const auto& values = frame.get_column<double>(std::string{column}.c_str());
    if (values.empty()) {
        throw fincore_error{validation_error("factor data must not be empty")};
    }
    double total = 0.0;
    for (const double value : values) {
        total += value;
    }
    return total / static_cast<double>(values.size());
}

std::vector<timestamp> positional_index_for(const dataframe& factor_data) {
    const auto& index = factor_data.get_index();
    std::vector<timestamp> unique_check{index.begin(), index.end()};
    std::sort(unique_check.begin(), unique_check.end());
    if (std::adjacent_find(unique_check.begin(), unique_check.end()) ==
        unique_check.end()) {
        return std::vector<timestamp>{index.begin(), index.end()};
    }
    std::vector<timestamp> ordinal;
    ordinal.reserve(index.size());
    for (std::size_t row = 0U; row < index.size(); ++row) {
        ordinal.push_back(static_cast<timestamp>(row));
    }
    return ordinal;
}

dataframe normalized_factor_frame(const dataframe& factor_data,
                                  const std::span<const std::string_view> factors,
                                  const std::vector<timestamp>& index) {
    if (factor_data.get_index() == index) {
        return factor_data;
    }
    dataframe normalized;
    normalized.load_index(std::vector<timestamp>{index});
    for (const std::string_view factor : factors) {
        const auto values = require_double_column(factor_data, factor);
        normalized.load_column<double>(
            std::string{factor}.c_str(),
            std::vector<double>{values.begin(), values.end()},
            hmdf::nan_policy::dont_pad_with_nans);
    }
    return normalized;
}

idiosyncratic_risk_result calculate_idiosyncratic_risk_with_model(
    const dataframe& returns, const dataframe& factor_data,
    const FamaFrenchModel& model) {
    const double risk_free = model.risk_free_rate();
    if (!std::isfinite(risk_free)) {
        throw input_error{"risk_free must be finite"};
    }
    if (returns.get_index().size() != factor_data.get_index().size()) {
        throw input_error{
            "returns and factor_data must contain the same number of rows"};
    }
    if (returns.get_index().empty()) {
        throw input_error{"returns must contain at least one row"};
    }
    const auto assets = double_columns(returns);
    if (assets.empty()) {
        throw input_error{"returns must contain at least one asset column"};
    }
    const auto factor_columns = double_columns(factor_data);
    for (const std::string_view required_factor : model.factors()) {
        if (std::find(factor_columns.begin(), factor_columns.end(),
                      std::string{required_factor}) == factor_columns.end()) {
            throw input_error{"factor_data is missing required Fama-French "
                              "factor column: " +
                              std::string{required_factor}};
        }
    }

    const bool pre_fitted = model.alpha().has_value();
    const auto eval_index = positional_index_for(factor_data);
    const dataframe aligned_factors =
        normalized_factor_frame(factor_data, model.factors(), eval_index);

    idiosyncratic_risk_result result;
    result.assets = assets;
    result.specific_volatility.reserve(assets.size());

    try {
        if (pre_fitted) {
            const dataframe predicted_frame = model.predict(aligned_factors);
            const auto& predicted = predicted_frame.get_column<double>(
                factor_regression_fitted_column.data());
            const auto mkt_it = model.betas().find("MKT");
            result.market_beta =
                mkt_it != model.betas().end() ? mkt_it->second : 0.0;
            for (const std::string& asset : assets) {
                const auto values = require_double_column(returns, asset);
                std::vector<double> residuals;
                residuals.reserve(values.size());
                for (std::size_t row = 0U; row < values.size(); ++row) {
                    const double residual =
                        (values[row] - risk_free) - predicted[row];
                    if (!std::isfinite(residual)) {
                        throw input_error{
                            "idiosyncratic risk residuals must be finite"};
                    }
                    residuals.push_back(residual);
                }
                result.specific_volatility.push_back(population_std(residuals));
            }
        } else {
            for (std::size_t asset_index = 0U; asset_index < assets.size();
                 ++asset_index) {
                const std::string& asset = assets[asset_index];
                const dataframe asset_frame =
                    excess_returns_frame(returns, eval_index, asset, 0.0);
                FamaFrenchModel asset_model{model.model_type(), risk_free};
                const auto fit_result =
                    asset_model.fit(asset_frame, aligned_factors, asset);
                if (asset_index == 0U) {
                    const auto mkt_it = fit_result.betas.find("MKT");
                    result.market_beta =
                        mkt_it != fit_result.betas.end() ? mkt_it->second : 0.0;
                }
                const auto& residuals = fit_result.residuals.get_column<double>(
                    factor_regression_residual_column.data());
                result.specific_volatility.push_back(
                    population_std(std::span<const double>{residuals}));
            }
        }
    } catch (const fincore_error& err) {
        throw input_error{err.what()};
    }
    return result;
}

}  // namespace

idiosyncratic_risk_result calculate_idiosyncratic_risk(
    const dataframe& returns, const dataframe& factor_data,
    const FamaFrenchModel& model) {
    return calculate_idiosyncratic_risk_with_model(returns, factor_data, model);
}

idiosyncratic_risk_result calculate_idiosyncratic_risk(
    const dataframe& returns, const dataframe& factor_data,
    const std::optional<double> market_beta, const double risk_free) {
    if (!std::isfinite(risk_free)) {
        throw input_error{"risk_free must be finite"};
    }
    if (!market_beta.has_value()) {
        const FamaFrenchModel default_model{"5factor", risk_free};
        return calculate_idiosyncratic_risk_with_model(returns, factor_data,
                                                       default_model);
    }

    if (returns.get_index().size() != factor_data.get_index().size()) {
        throw input_error{
            "returns and factor_data must contain the same number of rows"};
    }
    if (returns.get_index().empty()) {
        throw input_error{"returns must contain at least one row"};
    }
    const auto assets = double_columns(returns);
    if (assets.empty()) {
        throw input_error{"returns must contain at least one asset column"};
    }
    const auto factor_columns = double_columns(factor_data);
    if (std::find(factor_columns.begin(), factor_columns.end(), "MKT") ==
        factor_columns.end()) {
        throw input_error{"factor_data must contain a double MKT column"};
    }
    const double beta = *market_beta;
    if (!std::isfinite(beta)) {
        throw input_error{"market beta must be finite"};
    }
    const auto& market = factor_data.get_column<double>("MKT");
    const double market_variance =
        population_variance(std::span<const double>{market}, risk_free);
    idiosyncratic_risk_result result;
    result.market_beta = beta;
    result.assets = assets;
    result.specific_volatility.reserve(assets.size());
    for (const auto& asset : assets) {
        const auto& values = returns.get_column<double>(asset.c_str());
        const double total_variance =
            population_variance(std::span<const double>{values}, risk_free);
        const double idiosyncratic_variance =
            total_variance - beta * beta * market_variance;
        result.specific_volatility.push_back(
            idiosyncratic_variance > 0.0 ? std::sqrt(idiosyncratic_variance)
                                         : 0.0);
    }
    return result;
}

dataframe fetch_ff_factors(const std::string_view start,
                           const std::string_view end,
                           const std::string_view library,
                           const fama_french_provider& provider,
                           const bool copy) {
    if (!provider) {
        throw fincore_error{validation_error(
            "Fama-French provider must be callable", "provider")};
    }
    if (start.empty() || end.empty()) {
        throw fincore_error{validation_error(
            "Fama-French start and end dates must not be empty", "start")};
    }
    if (library.empty()) {
        throw fincore_error{validation_error(
            "Fama-French library must not be empty", "library")};
    }
    dataframe frame = provider(start, end, library);
    validate_provider_frame(frame, "Fama-French provider");
    // Native results always own their buffers. ``copy=false`` cannot expose
    // provider-owned storage, so it still yields a detached value copy.
    (void)copy;
    return frame;
}

dataframe fetch_ff_factors(const std::string_view start,
                           const std::string_view end,
                           const fama_french_provider& provider,
                           const std::string_view library, const bool copy) {
    return fetch_ff_factors(start, end, library, provider, copy);
}

FamaFrenchModel::FamaFrenchModel(std::string model_type,
                                 const double risk_free_rate)
    : model_type_(std::move(model_type)), risk_free_rate_(risk_free_rate) {
    if (!std::isfinite(risk_free_rate_)) {
        throw fincore_error{validation_error(
            "risk_free_rate must be finite", "risk_free_rate")};
    }
    if (model_type_ == "3factor") {
        factors_.assign(FF3_FACTORS.begin(), FF3_FACTORS.end());
    } else if (model_type_ == "5factor") {
        factors_.assign(FF5_FACTORS.begin(), FF5_FACTORS.end());
    } else if (model_type_ == "4factor_mom") {
        factors_.assign(FF4MOM_FACTORS.begin(), FF4MOM_FACTORS.end());
    } else {
        throw fincore_error{validation_error(
            "Unknown model_type: " + model_type_ +
                ". Use: '3factor', '5factor', '4factor_mom'",
            "model_type", model_type_)};
    }
}

const std::string& FamaFrenchModel::model_type() const noexcept {
    return model_type_;
}

double FamaFrenchModel::risk_free_rate() const noexcept {
    return risk_free_rate_;
}

std::span<const std::string_view> FamaFrenchModel::factors() const noexcept {
    return factors_;
}

const std::map<std::string, double>& FamaFrenchModel::betas() const noexcept {
    return betas_;
}

std::optional<double> FamaFrenchModel::alpha() const noexcept { return alpha_; }

std::string FamaFrenchModel::resolve_returns_column(
    const dataframe& returns, const std::string_view returns_column) const {
    if (!returns_column.empty()) {
        return std::string{returns_column};
    }
    // Source semantics: a multi-column DataFrame uses its first column as the
    // dependent variable for a single-asset regression.
    return first_double_column(returns, "Fama-French returns");
}

fama_french_fit_result FamaFrenchModel::fit(const dataframe& returns,
                                            const dataframe& factor_data,
                                            const std::string_view returns_column) {
    const std::string column = resolve_returns_column(returns, returns_column);
    std::optional<dataframe> adjusted_returns;
    const dataframe* regression_returns = &returns;
    if (risk_free_rate_ != 0.0) {
        adjusted_returns.emplace(excess_returns_frame(
            returns, returns.get_index(), column, risk_free_rate_));
        regression_returns = &*adjusted_returns;
    }
    const auto regression = fit_factor_regression(
        *regression_returns, factor_data, factors_, column);
    const auto& coefficient_values = regression.coefficients.get_column<double>(
        factor_regression_coefficient_column.data());

    fama_french_fit_result result;
    result.alpha = regression.alpha;
    result.r_squared = regression.r_squared;
    result.fitted_returns = regression.fitted_returns;
    result.residuals = regression.residuals;
    for (std::size_t position = 0U; position < factors_.size(); ++position) {
        result.betas.emplace(std::string{factors_[position]},
                             coefficient_values[position + 1U]);
    }
    alpha_ = result.alpha;
    betas_ = result.betas;
    return result;
}

dataframe FamaFrenchModel::predict(const dataframe& factor_data) const {
    if (!alpha_.has_value()) {
        throw fincore_error{make_error(
            "RuntimeError", "fincore.model_not_fit",
            "Model must be fit before prediction")};
    }
    const auto& index = factor_data.get_index();
    std::vector<double> values(index.size(), *alpha_);
    for (const std::string_view factor : factors_) {
        const auto& column =
            factor_data.get_column<double>(std::string{factor}.c_str());
        if (column.size() != index.size()) {
            throw fincore_error{validation_error(
                "factor data column length must match the index", "factor_data")};
        }
        const double beta = betas_.at(std::string{factor});
        for (std::size_t row = 0U; row < index.size(); ++row) {
            values[row] += beta * column[row];
        }
    }
    return make_series(std::vector<timestamp>{index.begin(), index.end()},
                       factor_regression_fitted_column, std::move(values));
}

dataframe FamaFrenchModel::get_factor_exposures(
    const dataframe& returns, const dataframe& factor_data,
    const std::optional<std::size_t> rolling_window,
    const std::string_view returns_column) const {
    const auto& index = returns.get_index();
    if (index != factor_data.get_index()) {
        throw fincore_error{validation_error(
            "returns and factor_data must share the same index", "returns")};
    }
    const std::string column = resolve_returns_column(returns, returns_column);
    const std::size_t N = index.size();
    const std::size_t K = factors_.size();
    const std::size_t P = K + 1U;
    const double nan_val = std::numeric_limits<double>::quiet_NaN();

    std::vector<double> alpha_values(N, nan_val);
    std::vector<std::vector<double>> beta_values(K, std::vector<double>(N, nan_val));

    if (N > K && P <= 6U) {
        const auto ret_span = require_double_column(returns, column);
        std::array<std::span<const double>, 5> fac_spans{};
        for (std::size_t k = 0U; k < K; ++k) {
            fac_spans[k] = require_double_column(factor_data, factors_[k]);
        }

        bool all_clean = std::isfinite(risk_free_rate_);
        if (all_clean) {
            bool sorted_strict = true;
            for (std::size_t i = 1U; i < N; ++i) {
                if (!(index[i] > index[i - 1U])) {
                    sorted_strict = false;
                    break;
                }
            }
            if (!sorted_strict) {
                std::unordered_set<timestamp> seen;
                seen.reserve(N);
                for (const timestamp ts : index) {
                    if (!seen.insert(ts).second) {
                        all_clean = false;
                        break;
                    }
                }
            }
        }
        if (all_clean) {
            for (std::size_t i = 0U; i < N && all_clean; ++i) {
                if (!std::isfinite(ret_span[i])) {
                    all_clean = false;
                    break;
                }
                for (std::size_t k = 0U; k < K; ++k) {
                    if (!std::isfinite(fac_spans[k][i])) {
                        all_clean = false;
                        break;
                    }
                }
            }
        }

        if (all_clean) {
            struct qr_state {
                std::array<double, 42> r{};
                double max_scale{1.0};
            };
            const auto absorb_row = [&](qr_state& st,
                                        std::array<double, 7>& v,
                                        const std::size_t start_col) {
                for (std::size_t col = start_col; col < P; ++col) {
                    const double x = v[col];
                    if (x == 0.0) {
                        continue;
                    }
                    const double d = st.r[col * 7U + col];
                    const double ad = std::abs(d);
                    const double ax = std::abs(x);
                    const double h =
                        (ad < 1e150 && ax < 1e150 && (ad > 1e-150 || ax > 1e-150))
                            ? std::sqrt(d * d + x * x)
                            : std::hypot(d, x);
                    const double inv_h = 1.0 / h;
                    const double c = d * inv_h;
                    const double s = x * inv_h;
                    st.r[col * 7U + col] = h;
                    for (std::size_t j = col + 1U; j <= P; ++j) {
                        const double rj = st.r[col * 7U + j];
                        const double vj = v[j];
                        st.r[col * 7U + j] = c * rj + s * vj;
                        v[j] = -s * rj + c * vj;
                    }
                }
            };
            const auto push_obs = [&](qr_state& st, const std::size_t row) {
                std::array<double, 7> v{};
                v[0] = 1.0;
                for (std::size_t k = 0U; k < K; ++k) {
                    const double raw = fac_spans[k][row];
                    v[k + 1U] = raw;
                    st.max_scale = std::max(st.max_scale, std::abs(raw));
                }
                v[P] = ret_span[row] - risk_free_rate_;
                absorb_row(st, v, 0U);
            };
            const auto merge_qr = [&](const qr_state& a, const qr_state& b) {
                qr_state out = a;
                out.max_scale = std::max(a.max_scale, b.max_scale);
                for (std::size_t r = 0U; r < P; ++r) {
                    std::array<double, 7> v{};
                    bool non_zero = false;
                    for (std::size_t j = r; j <= P; ++j) {
                        v[j] = b.r[r * 7U + j];
                        if (j < P && v[j] != 0.0) {
                            non_zero = true;
                        }
                    }
                    if (non_zero) {
                        absorb_row(out, v, r);
                    }
                }
                return out;
            };

            const bool use_rolling =
                rolling_window.has_value() && *rolling_window > 0U;
            const std::size_t B = use_rolling ? *rolling_window : N;
            std::vector<qr_state> prefix;
            std::vector<qr_state> suffix;
            if (use_rolling) {
                prefix.resize(N);
                suffix.resize(N);
                for (std::size_t b0 = 0U; b0 < N; b0 += B) {
                    const std::size_t b1 = std::min(N, b0 + B);
                    qr_state acc{};
                    for (std::size_t i = b0; i < b1; ++i) {
                        push_obs(acc, i);
                        prefix[i] = acc;
                    }
                    qr_state rev{};
                    for (std::size_t i = b1; i > b0; --i) {
                        push_obs(rev, i - 1U);
                        suffix[i - 1U] = rev;
                    }
                }
            }

            std::vector<double> qr_mat;
            std::vector<double> qr_rhs;
            const auto solve_qr_window = [&](const std::size_t start,
                                             const std::size_t end,
                                             std::array<double, 6>& coef_out) {
                const std::size_t W = end - start;
                qr_mat.assign(W * P, 1.0);
                qr_rhs.resize(W);
                double scale = 1.0;
                for (std::size_t r = 0U; r < W; ++r) {
                    qr_rhs[r] = ret_span[start + r] - risk_free_rate_;
                    if (!std::isfinite(qr_rhs[r])) {
                        throw input_error{
                            "factor regression selected values must be finite"};
                    }
                    for (std::size_t k = 0U; k < K; ++k) {
                        const double v = fac_spans[k][start + r];
                        qr_mat[r * P + k + 1U] = v;
                        scale = std::max(scale, std::abs(v));
                    }
                }
                const double dim = static_cast<double>(W > P ? W : P);
                const double rel_tol =
                    std::numeric_limits<double>::epsilon() * dim;
                for (std::size_t col = 0U; col < P; ++col) {
                    const std::size_t diag = col * P + col;
                    double tail = 0.0;
                    for (std::size_t r = col + 1U; r < W; ++r) {
                        tail = std::hypot(tail, qr_mat[r * P + col]);
                    }
                    const double lead = qr_mat[diag];
                    if (tail != 0.0) {
                        const double beta =
                            -std::copysign(std::hypot(lead, tail), lead);
                        const double denom = lead - beta;
                        if (denom == 0.0 || !std::isfinite(denom)) {
                            throw input_error{
                                "factor regression design is rank deficient"};
                        }
                        const double tau = (beta - lead) / beta;
                        qr_mat[diag] = beta;
                        for (std::size_t r = col + 1U; r < W; ++r) {
                            qr_mat[r * P + col] /= denom;
                        }
                        for (std::size_t tgt = col + 1U; tgt < P; ++tgt) {
                            double proj = qr_mat[col * P + tgt];
                            for (std::size_t r = col + 1U; r < W; ++r) {
                                proj += qr_mat[r * P + col] *
                                        qr_mat[r * P + tgt];
                            }
                            proj *= tau;
                            qr_mat[col * P + tgt] -= proj;
                            for (std::size_t r = col + 1U; r < W; ++r) {
                                qr_mat[r * P + tgt] -=
                                    qr_mat[r * P + col] * proj;
                            }
                        }
                        double rproj = qr_rhs[col];
                        for (std::size_t r = col + 1U; r < W; ++r) {
                            rproj += qr_mat[r * P + col] * qr_rhs[r];
                        }
                        rproj *= tau;
                        qr_rhs[col] -= rproj;
                        for (std::size_t r = col + 1U; r < W; ++r) {
                            qr_rhs[r] -= qr_mat[r * P + col] * rproj;
                        }
                    }
                    const double dmag = std::abs(qr_mat[diag]);
                    if (!std::isfinite(dmag) || !(dmag / scale > rel_tol)) {
                        throw input_error{
                            "factor regression design is rank deficient"};
                    }
                }
                for (std::size_t off = 0U; off < P; ++off) {
                    const std::size_t r = P - 1U - off;
                    double val = qr_rhs[r];
                    for (std::size_t c = r + 1U; c < P; ++c) {
                        val -= qr_mat[r * P + c] * coef_out[c];
                    }
                    val /= qr_mat[r * P + r];
                    if (!std::isfinite(val)) {
                        throw input_error{
                            "factor regression numerical intermediate is not finite"};
                    }
                    coef_out[r] = val;
                }
            };

            qr_state expanding{};
            for (std::size_t position = 0U; position < N; ++position) {
                if (!use_rolling) {
                    push_obs(expanding, position);
                }
                const std::size_t start =
                    use_rolling
                        ? (position + 1U > B ? position + 1U - B : 0U)
                        : 0U;
                const std::size_t end = position + 1U;
                if (!(end > start && end - start > K)) {
                    continue;
                }
                const qr_state st =
                    !use_rolling
                        ? expanding
                        : ((start / B == position / B)
                               ? prefix[position]
                               : merge_qr(suffix[start], prefix[position]));
                const std::size_t W = end - start;
                const double guard_tol = 1e-3;
                bool fast_ok = std::isfinite(st.max_scale);
                for (std::size_t i = 0U; i < P && fast_ok; ++i) {
                    const double dmag = std::abs(st.r[i * 7U + i]);
                    if (!std::isfinite(dmag) ||
                        !(dmag / st.max_scale > guard_tol)) {
                        fast_ok = false;
                    }
                }
                std::array<double, 6> coef{};
                if (fast_ok) {
                    for (std::size_t off = 0U; off < P; ++off) {
                        const std::size_t i = P - 1U - off;
                        double s = st.r[i * 7U + P];
                        for (std::size_t j = i + 1U; j < P; ++j) {
                            s -= st.r[i * 7U + j] * coef[j];
                        }
                        coef[i] = s / st.r[i * 7U + i];
                        if (!std::isfinite(coef[i])) {
                            fast_ok = false;
                        }
                    }
                }
                if (!fast_ok) {
                    solve_qr_window(start, end, coef);
                }
                alpha_values[position] = coef[0];
                for (std::size_t k = 0U; k < K; ++k) {
                    beta_values[k][position] = coef[k + 1U];
                }
            }

            dataframe exposures;
            exposures.load_index(
                std::vector<timestamp>{index.begin(), index.end()});
            exposures.load_column<double>(factor_regression_alpha_name.data(),
                                          std::move(alpha_values),
                                          hmdf::nan_policy::dont_pad_with_nans);
            for (std::size_t factor = 0U; factor < K; ++factor) {
                exposures.load_column<double>(
                    std::string{factors_[factor]}.c_str(),
                    std::move(beta_values[factor]),
                    hmdf::nan_policy::dont_pad_with_nans);
            }
            return exposures;
        }
    }

    std::vector<std::string_view> return_columns{column};
    for (std::size_t position = 0U; position < N; ++position) {
        const std::size_t start =
            rolling_window.has_value() && *rolling_window > 0U
                ? (position + 1U > *rolling_window
                       ? position + 1U - *rolling_window
                       : 0U)
                : 0U;
        const std::size_t end = position + 1U;
        if (end > start && end - start > K) {
            const auto window_returns = slice_frame(
                returns, start, end, return_columns, risk_free_rate_);
            const auto window_factors =
                slice_frame(factor_data, start, end, factors_);
            const auto regression = fit_factor_regression(
                window_returns, window_factors, factors_, column);
            const auto& coefficients = regression.coefficients.get_column<double>(
                factor_regression_coefficient_column.data());
            alpha_values[position] = coefficients.front();
            for (std::size_t factor = 0U; factor < K; ++factor) {
                beta_values[factor][position] = coefficients[factor + 1U];
            }
        }
    }

    dataframe exposures;
    exposures.load_index(std::vector<timestamp>{index.begin(), index.end()});
    exposures.load_column<double>(factor_regression_alpha_name.data(),
                                  std::move(alpha_values),
                                  hmdf::nan_policy::dont_pad_with_nans);
    for (std::size_t factor = 0U; factor < K; ++factor) {
        exposures.load_column<double>(std::string{factors_[factor]}.c_str(),
                                      std::move(beta_values[factor]),
                                      hmdf::nan_policy::dont_pad_with_nans);
    }
    return exposures;
}

std::map<std::string, double> FamaFrenchModel::attribution_decomposition(
    const dataframe& returns, const dataframe& factor_data,
    const std::string_view returns_column) {
    const std::string column = resolve_returns_column(returns, returns_column);
    const auto regression = fit(returns, factor_data, column);
    const double total_return = column_mean(returns, column) - risk_free_rate_;

    std::map<std::string, double> result;
    result.emplace("alpha", regression.alpha);
    double specific = 0.0;
    for (const auto& [factor, beta] : regression.betas) {
        const double contribution = beta * column_mean(factor_data, factor);
        specific += contribution;
        result.emplace(factor + "_attribution", contribution);
    }
    result.emplace("specific_return", specific);
    result.emplace("common_return", total_return);
    result.emplace("unexplained", total_return - regression.alpha - specific);
    return result;
}

}  // namespace fincore
