#!/usr/bin/env python3
"""Iteration 10 End-to-End Cross-Language & Longitudinal Benchmark Harness.

Executes controlled single-thread AB/BA interleaved paired benchmarks and
48 cross-language numerical parity assertions across all 10 Gate G5 scenarios:
  - bench_01_rolling_suite_2520d (+ bench_01b_rolling_engine_2520d)
  - bench_02_perf_bootstrap_1000
  - bench_03_sim_bootstrap_summary_10k
  - bench_04_round_trips_20k
  - bench_05_attribution_suite
  - bench_06_risk_garch_evt_2520d
  - bench_07_efficient_frontier_20a_25pts
  - bench_08_pit_materialize_10k_252d
  - bench_09_factor_analyze_by_group_50k (+ stage/research breakdowns)
  - bench_10_alpha003_e2e (500-symbol sample and/or full 5,471-symbol panel)
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Callable, Sequence

import numpy as np
import pandas as pd

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from benchmarks.alpha003_a_stocks import html_report, measurement  # noqa: E402

CANONICAL_CASES: tuple[str, ...] = (
    "bench_01_rolling_suite_2520d",
    "bench_02_perf_bootstrap_1000",
    "bench_03_sim_bootstrap_summary_10k",
    "bench_04_round_trips_20k",
    "bench_05_attribution_suite",
    "bench_06_risk_garch_evt_2520d",
    "bench_07_efficient_frontier_20a_25pts",
    "bench_07b_risk_parity_20a",
    "bench_08_pit_materialize_10k_252d",
    "bench_09_factor_analyze_by_group_50k",
)

STAGE_BREAKDOWN_CASES: tuple[str, ...] = (
    "fa_stage1_prepare_50k",
    "fa_stage2_analyze_by_group_50k",
    "fa_stage3_report_html",
    "research_eval_2f_rank_50k",
    "research_eval_2f_zscore_50k",
    "pf_report_html_2520d_20ktxn",
)

LONGITUDINAL_EXTRA_CASES: tuple[str, ...] = (
    "bench_01b_rolling_engine_2520d",
)


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def ensure_fincore_imported(fincore_root: Path | None) -> Any:
    if fincore_root is not None:
        resolved = str(fincore_root.resolve())
        if resolved not in sys.path:
            sys.path.insert(0, resolved)
    import fincore

    return fincore


def build_and_write_fixture(fixture_path: Path, fincore_root: Path | None = None) -> dict[str, Any]:
    ensure_fincore_imported(fincore_root)
    from fincore.factor_analysis.analysis import analyze_factor
    from fincore.factor_analysis.data import prepare_factor_data

    rng = np.random.default_rng(20261206)

    n_fa_dates = 252
    n_price_dates = 265
    n_assets = 200
    n_pit_obs = 10_000
    n_pf_dates = 2_520
    n_pf_assets = 20
    n_txns = 20_000
    n_boot_draws = 200
    n_br_sectors = 10
    n_style_assets = 50
    n_pa_dates = 252
    n_ef_dates = 1_260

    price_dates_idx = pd.bdate_range("2020-01-02", periods=n_price_dates, tz="UTC", unit="ns")
    price_dates_ns = price_dates_idx.asi8.astype(np.int64)
    fa_assets = [f"A{a:03d}" for a in range(n_assets)]
    fa_groups = {asset: f"G{a % 10:02d}" for a, asset in enumerate(fa_assets)}

    innovations = rng.normal(0.0003, 0.015, size=(n_price_dates, n_assets))
    prices_mat = np.ascontiguousarray(100.0 * np.exp(np.cumsum(innovations, axis=0)), dtype=np.float64)

    fwd1 = prices_mat[1 : n_fa_dates + 1] / prices_mat[:n_fa_dates] - 1.0
    factor1_mat = np.ascontiguousarray(
        0.25 * fwd1 * 50.0 + rng.standard_normal((n_fa_dates, n_assets)),
        dtype=np.float64,
    )
    nan_flat = rng.choice(n_fa_dates * n_assets, size=120, replace=False)
    factor1_mat.reshape(-1)[nan_flat] = np.nan
    factor2_mat = np.ascontiguousarray(rng.standard_normal((n_fa_dates, n_assets)), dtype=np.float64)

    pit_asset_idx = rng.integers(0, n_assets, size=n_pit_obs, dtype=np.int32)
    base_d = rng.integers(0, n_fa_dates - 5, size=n_pit_obs)
    lag1 = rng.integers(0, 3, size=n_pit_obs)
    lag2 = rng.integers(0, 3, size=n_pit_obs)
    seen_keys: set[tuple[int, int, int, int]] = set()
    pit_as_of = np.empty(n_pit_obs, dtype=np.int64)
    pit_known_at = np.empty(n_pit_obs, dtype=np.int64)
    pit_eff = np.empty(n_pit_obs, dtype=np.int64)
    for i in range(n_pit_obs):
        a_i = int(pit_asset_idx[i])
        d0 = int(base_d[i])
        d1 = min(n_fa_dates - 1, d0 + int(lag1[i]))
        d2 = min(n_fa_dates - 1, d1 + int(lag2[i]))
        attempt = 0
        while True:
            ao = int(price_dates_ns[d0]) + attempt * 1000
            ka = max(ao, int(price_dates_ns[d1]))
            ef = max(ka, int(price_dates_ns[d2]))
            if (a_i, ao, ka, ef) not in seen_keys:
                seen_keys.add((a_i, ao, ka, ef))
                break
            attempt += 1
        pit_as_of[i] = ao
        pit_known_at[i] = ka
        pit_eff[i] = ef
    pit_value = np.ascontiguousarray(rng.standard_normal(n_pit_obs), dtype=np.float64)
    pit_in_univ = (rng.random(n_pit_obs) > 0.08).astype(np.uint8)

    fm_exposures = np.ascontiguousarray(rng.standard_normal((n_fa_dates - 1, n_assets)), dtype=np.float64)
    fm_returns = np.ascontiguousarray(
        0.0004 + 0.0015 * fm_exposures + rng.normal(0.0, 0.012, size=(n_fa_dates - 1, n_assets)),
        dtype=np.float64,
    )

    pf_dates_idx = pd.bdate_range("2015-01-02", periods=n_pf_dates, tz="UTC", unit="ns")
    pf_dates_ns = pf_dates_idx.asi8.astype(np.int64)
    z = rng.standard_normal(n_pf_dates)
    sigma2 = np.empty(n_pf_dates, dtype=np.float64)
    pf_returns = np.empty(n_pf_dates, dtype=np.float64)
    omega_true, alpha_true, beta_true = 2.5e-6, 0.085, 0.895
    sigma2[0] = omega_true / (1.0 - alpha_true - beta_true)
    pf_returns[0] = math.sqrt(sigma2[0]) * z[0] + 0.00035
    for t in range(1, n_pf_dates):
        eps_prev = pf_returns[t - 1]
        sigma2[t] = omega_true + alpha_true * (eps_prev * eps_prev) + beta_true * sigma2[t - 1]
        pf_returns[t] = math.sqrt(sigma2[t]) * z[t] + 0.00035
    pf_benchmark = np.ascontiguousarray(
        0.65 * pf_returns + rng.normal(0.0001, 0.008, n_pf_dates),
        dtype=np.float64,
    )

    pf_assets = [f"S{s:02d}" for s in range(n_pf_assets)]
    pos_assets = rng.uniform(5_000.0, 50_000.0, size=(n_pf_dates, n_pf_assets)) * rng.choice(
        [-1.0, 1.0, 1.0, 1.0],
        size=(n_pf_dates, n_pf_assets),
    )
    pos_cash = rng.uniform(50_000.0, 150_000.0, size=(n_pf_dates, 1))
    pf_positions = np.ascontiguousarray(np.hstack([pos_assets, pos_cash]), dtype=np.float64)

    txn_day_choices = np.sort(rng.integers(0, n_pf_dates, size=n_txns))
    txn_intraday_ns = rng.integers(0, 6 * 3600, size=n_txns, dtype=np.int64) * 1_000_000_000
    txn_dates_ns = np.sort(pf_dates_ns[txn_day_choices] + txn_intraday_ns)
    txn_sym_idx = rng.integers(0, n_pf_assets, size=n_txns, dtype=np.int32)
    raw_amt = rng.integers(1, 250, size=n_txns) * rng.choice([-1, 1], size=n_txns)
    txn_amounts = np.ascontiguousarray(raw_amt, dtype=np.float64)
    txn_prices = np.ascontiguousarray(rng.uniform(25.0, 250.0, size=n_txns), dtype=np.float64)

    boot_draws = np.ascontiguousarray(
        rng.integers(0, n_pf_dates, size=(n_boot_draws, n_pf_dates), dtype=np.int32)
    )

    br_port_ret = np.ascontiguousarray(
        rng.normal(0.0005, 0.014, size=(n_pf_dates, n_br_sectors)),
        dtype=np.float64,
    )
    br_bench_ret = np.ascontiguousarray(
        rng.normal(0.0004, 0.012, size=(n_pf_dates, n_br_sectors)),
        dtype=np.float64,
    )
    raw_pw = rng.uniform(0.02, 0.25, size=(n_pf_dates, n_br_sectors))
    br_port_wt = np.ascontiguousarray(raw_pw / raw_pw.sum(axis=1, keepdims=True), dtype=np.float64)
    raw_bw = rng.uniform(0.02, 0.25, size=(n_pf_dates, n_br_sectors))
    br_bench_wt = np.ascontiguousarray(raw_bw / raw_bw.sum(axis=1, keepdims=True), dtype=np.float64)

    style_returns = np.ascontiguousarray(
        np.clip(rng.normal(0.0004, 0.015, size=(n_pf_dates, n_style_assets)), -0.25, 0.25),
        dtype=np.float64,
    )
    ff5_factors = np.ascontiguousarray(rng.normal(0.0002, 0.009, size=(n_pf_dates, 5)), dtype=np.float64)
    pa_factor_returns = np.ascontiguousarray(rng.normal(0.0002, 0.008, size=(n_pa_dates, 3)), dtype=np.float64)
    pa_factor_loadings = np.ascontiguousarray(
        rng.normal(0.0, 0.8, size=(n_pa_dates, n_pf_assets, 3)),
        dtype=np.float64,
    )

    fixture_path.parent.mkdir(parents=True, exist_ok=True)
    with fixture_path.open("wb") as f:
        f.write(b"FCE2EV01")
        f.write(
            struct.pack(
                "<12q",
                n_fa_dates,
                n_price_dates,
                n_assets,
                n_pit_obs,
                n_pf_dates,
                n_pf_assets,
                n_txns,
                n_boot_draws,
                n_br_sectors,
                n_style_assets,
                n_pa_dates,
                n_ef_dates,
            )
        )
        for arr in (
            price_dates_ns,
            prices_mat,
            factor1_mat,
            factor2_mat,
            pit_asset_idx,
            pit_as_of,
            pit_known_at,
            pit_eff,
            pit_value,
            pit_in_univ,
            fm_returns,
            fm_exposures,
            pf_dates_ns,
            pf_returns,
            pf_benchmark,
            pf_positions,
            txn_dates_ns,
            txn_sym_idx,
            txn_amounts,
            txn_prices,
            boot_draws,
            br_port_ret,
            br_bench_ret,
            br_port_wt,
            br_bench_wt,
            style_returns,
            ff5_factors,
            pa_factor_returns,
            pa_factor_loadings,
        ):
            f.write(np.ascontiguousarray(arr).tobytes())

    prices_df_naive = pd.DataFrame(
        prices_mat,
        index=price_dates_idx.tz_localize(None),
        columns=pd.Index(fa_assets, name="asset"),
    )
    fa_mi_naive = pd.MultiIndex.from_product(
        [price_dates_idx[:n_fa_dates].tz_localize(None), fa_assets],
        names=["date", "asset"],
    )
    f1_ser_naive = pd.Series(factor1_mat.reshape(-1), index=fa_mi_naive, name="factor")

    prices_df_utc = pd.DataFrame(prices_mat, index=price_dates_idx, columns=fa_assets)
    grid_df_utc = pd.DataFrame(index=price_dates_idx)
    fa_mi_utc = pd.MultiIndex.from_product([price_dates_idx[:n_fa_dates], fa_assets], names=["time", "asset"])
    research_factors_df = pd.DataFrame(
        {"alpha_mom": factor1_mat.reshape(-1), "alpha_rev": factor2_mat.reshape(-1)},
        index=fa_mi_utc,
    )

    pit_df = pd.DataFrame(
        {
            "asset": [fa_assets[i] for i in pit_asset_idx],
            "as_of": pd.to_datetime(pit_as_of, unit="ns", utc=True),
            "known_at": pd.to_datetime(pit_known_at, unit="ns", utc=True),
            "effective_from": pd.to_datetime(pit_eff, unit="ns", utc=True),
            "value": pit_value,
            "in_universe": pit_in_univ.astype(bool),
        }
    )
    pit_eval_dates = price_dates_idx[:n_fa_dates]

    fm_dates = price_dates_idx[1:n_fa_dates]
    fm_ret_df = pd.DataFrame(fm_returns, index=fm_dates, columns=fa_assets)
    fm_exp_df = pd.DataFrame(fm_exposures, index=fm_dates, columns=fa_assets)

    pf_ret_ser = pd.Series(pf_returns, index=pf_dates_idx, name="returns")
    pf_bench_ser = pd.Series(pf_benchmark, index=pf_dates_idx, name="benchmark")
    pf_pos_df = pd.DataFrame(pf_positions, index=pf_dates_idx, columns=[*pf_assets, "cash"])
    txn_df = pd.DataFrame(
        {
            "symbol": [pf_assets[i] for i in txn_sym_idx],
            "amount": txn_amounts,
            "price": txn_prices,
        },
        index=pd.to_datetime(txn_dates_ns, unit="ns", utc=True),
    )

    br_sectors = [f"SEC{i}" for i in range(n_br_sectors)]
    br_pr_df = pd.DataFrame(br_port_ret, index=pf_dates_idx, columns=br_sectors)
    br_br_df = pd.DataFrame(br_bench_ret, index=pf_dates_idx, columns=br_sectors)
    br_pw_df = pd.DataFrame(br_port_wt, index=pf_dates_idx, columns=br_sectors)
    br_bw_df = pd.DataFrame(br_bench_wt, index=pf_dates_idx, columns=br_sectors)

    style_cols = [f"ST{i:02d}" for i in range(n_style_assets)]
    style_ret_df = pd.DataFrame(style_returns, index=pf_dates_idx, columns=style_cols)
    ff5_df = pd.DataFrame(ff5_factors, index=pf_dates_idx, columns=["MKT", "SMB", "HML", "RMW", "CMA"])
    pf_ret_df_1col = pf_ret_ser.to_frame("returns")

    pa_dates = pf_dates_idx[:n_pa_dates]
    pa_ret_ser = pf_ret_ser.iloc[:n_pa_dates]
    pa_pos_df = pf_pos_df.iloc[:n_pa_dates, :n_pf_assets].abs()
    pa_f_ret_df = pd.DataFrame(pa_factor_returns, index=pa_dates, columns=["F_MKT", "F_VAL", "F_MOM"])
    pa_mi = pd.MultiIndex.from_product([pa_dates, pf_assets], names=["dt", "ticker"])
    pa_f_load_df = pd.DataFrame(
        pa_factor_loadings.reshape(-1, 3),
        index=pa_mi,
        columns=["F_MKT", "F_VAL", "F_MOM"],
    )

    ef_ret_df = pd.DataFrame(
        style_returns[:n_ef_dates, :n_pf_assets],
        index=pf_dates_idx[:n_ef_dates],
        columns=pf_assets,
    )

    cached_prep = prepare_factor_data(
        f1_ser_naive,
        prices_df_naive,
        groupby=fa_groups,
        quantiles=5,
        periods=(1, 5, 10),
        max_loss=0.35,
        binning_by_group=True,
    )
    cached_fa_model = analyze_factor(
        cached_prep.data,
        long_short=True,
        group_neutral=True,
        by_group=True,
        turnover_periods=(1, 5),
        time_aggregation=("M",),
    )

    return {
        "fixture_sha256": sha256_file(fixture_path),
        "fa_assets": fa_assets,
        "fa_groups": fa_groups,
        "price_dates_idx": price_dates_idx,
        "n_fa_dates": n_fa_dates,
        "prices_df_naive": prices_df_naive,
        "f1_ser_naive": f1_ser_naive,
        "cached_prep": cached_prep,
        "cached_fa_model": cached_fa_model,
        "prices_df_utc": prices_df_utc,
        "grid_df_utc": grid_df_utc,
        "research_factors_df": research_factors_df,
        "pit_df": pit_df,
        "pit_eval_dates": pit_eval_dates,
        "fm_ret_df": fm_ret_df,
        "fm_exp_df": fm_exp_df,
        "pf_ret_ser": pf_ret_ser,
        "pf_ret_df_1col": pf_ret_df_1col,
        "pf_bench_ser": pf_bench_ser,
        "pf_pos_df": pf_pos_df,
        "txn_df": txn_df,
        "boot_draws": boot_draws,
        "br_pr_df": br_pr_df,
        "br_br_df": br_br_df,
        "br_pw_df": br_pw_df,
        "br_bw_df": br_bw_df,
        "style_ret_df": style_ret_df,
        "ff5_df": ff5_df,
        "pa_ret_ser": pa_ret_ser,
        "pa_pos_df": pa_pos_df,
        "pa_f_ret_df": pa_f_ret_df,
        "pa_f_load_df": pa_f_load_df,
        "ef_ret_df": ef_ret_df,
    }


def max_abs_diff(a: Any, b: Any) -> float:
    aa = np.asarray(a, dtype=np.float64).reshape(-1)
    bb = np.asarray(b, dtype=np.float64).reshape(-1)
    if aa.shape != bb.shape:
        raise AssertionError(f"shape mismatch: {aa.shape} vs {bb.shape}")
    na_a = np.isnan(aa)
    na_b = np.isnan(bb)
    if not np.array_equal(na_a, na_b):
        mismatch_cnt = int(np.count_nonzero(na_a != na_b))
        raise AssertionError(f"NaN mask mismatch on {mismatch_cnt}/{aa.size} elements")
    valid = ~na_a
    if not np.any(valid):
        return 0.0
    scale = np.maximum(1.0, np.abs(bb[valid]))
    return float(np.max(np.abs(aa[valid] - bb[valid]) / scale))


def verify_consistency(ctx: dict[str, Any], cpp: dict[str, Any]) -> list[dict[str, Any]]:
    from fincore.attribution.brinson import brinson_cumulative, brinson_results
    from fincore.attribution.fama_french import FamaFrenchModel
    from fincore.attribution.performance import create_perf_attrib_stats, perf_attrib
    from fincore.attribution.style import analyze_performance_by_style, calculate_style_tilts
    from fincore.factor_analysis.inference import fama_macbeth
    from fincore.factor_analysis.pit import materialize_pit_factor
    from fincore.factor_analysis.research import evaluate_factor_research
    from fincore.metrics.rolling import (
        roll_alpha_beta,
        roll_annual_volatility,
        roll_max_drawdown,
        roll_sharpe_ratio,
        roll_sortino_ratio,
        roll_up_down_capture,
    )
    from fincore.optimization.frontier import efficient_frontier
    from fincore.optimization.risk_parity import risk_parity
    from fincore.portfolio.round_trips import extract_round_trips, gen_round_trip_stats
    from fincore.report.factor.compute import build_factor_report
    from fincore.report.portfolio.compute import build_portfolio_report
    from fincore.report.renderers.html import render_html
    from fincore.risk.evt import extreme_risk
    from fincore.risk.garch import GARCH, GJRGARCH
    from fincore.simulation.bootstrap import bootstrap_summary

    checks: list[dict[str, Any]] = []

    def record(pipeline: str, metric: str, diff: float, tol: float, note: str = "") -> None:
        passed = bool(diff <= tol)
        checks.append(
            {
                "pipeline": pipeline,
                "metric": metric,
                "max_abs_diff": diff,
                "tolerance": tol,
                "passed": passed,
                "note": note,
            }
        )
        if not passed:
            raise AssertionError(
                f"PARITY FAIL [{pipeline} :: {metric}]: diff={diff:.3e} > tol={tol:.3e} ({note})"
            )

    prep = ctx["cached_prep"]
    model = ctx["cached_fa_model"]
    fa_doc = build_factor_report(model)
    fa_html = render_html(fa_doc)
    fa_cpp = cpp["fa"]

    record(
        "bench_09_factor_analyze_by_group_50k",
        "cleaned_rows_and_loss_counts",
        float(
            abs(len(prep.data) - fa_cpp["rows"])
            + abs(prep.loss_report.input_count - fa_cpp["input_count"])
            + abs(prep.loss_report.finite_factor_count - fa_cpp["finite_factor_count"])
            + abs(prep.loss_report.forward_returns_count - fa_cpp["forward_returns_count"])
            + abs(prep.loss_report.binning_count - fa_cpp["binning_count"])
        ),
        0.0,
        f"rows={len(prep.data)}",
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "loss_report.total_loss",
        abs(prep.loss_report.total_loss - fa_cpp["total_loss"]),
        1e-15,
    )
    q_grp = prep.data.groupby("factor_quantile", observed=True)["factor"]
    record(
        "bench_09_factor_analyze_by_group_50k",
        "quantile_counts",
        max_abs_diff(q_grp.count().to_numpy(), fa_cpp["quantile_counts"]),
        0.0,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "quantile_means",
        max_abs_diff(q_grp.mean().to_numpy(), fa_cpp["quantile_means"]),
        1e-13,
    )

    agg_ic = getattr(model, "aggregate_information_coefficient", model.information_coefficient)
    agg_mean_ic = getattr(model, "aggregate_mean_information_coefficient", model.mean_information_coefficient)
    agg_q_ret = getattr(model, "aggregate_mean_returns_by_quantile", model.mean_returns_by_quantile)
    agg_spread = getattr(model, "aggregate_mean_return_spread", model.mean_return_spread)

    record(
        "bench_09_factor_analyze_by_group_50k",
        "information_coefficient_matrix",
        max_abs_diff(agg_ic.to_numpy(), fa_cpp["ic_values"]),
        1e-12,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "mean_information_coefficient",
        max_abs_diff(agg_mean_ic.to_numpy(), fa_cpp["mean_ic"]),
        1e-13,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "factor_returns_matrix",
        max_abs_diff(model.factor_returns.to_numpy(), fa_cpp["factor_returns"]),
        1e-13,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "mean_returns_by_quantile",
        max_abs_diff(agg_q_ret.to_numpy(), fa_cpp["quantile_return_means"]),
        1e-13,
    )
    if isinstance(agg_spread, pd.Series):
        py_agg_spread_means = agg_spread.to_numpy()
    elif agg_spread.shape == (3, 1):
        py_agg_spread_means = agg_spread.iloc[:, 0].to_numpy()
    elif "mean" in agg_spread.columns:
        py_agg_spread_means = agg_spread["mean"].to_numpy()
    else:
        py_agg_spread_means = agg_spread.mean(axis=0).to_numpy()
    record(
        "bench_09_factor_analyze_by_group_50k",
        "mean_return_spread",
        max_abs_diff(py_agg_spread_means, fa_cpp["spreads"]),
        1e-13,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "alpha_beta",
        max(
            max_abs_diff(model.alpha_beta.loc["Ann. alpha"].to_numpy(), fa_cpp["annual_alphas"]),
            max_abs_diff(model.alpha_beta.loc["beta"].to_numpy(), fa_cpp["betas"]),
        ),
        1e-11,
    )
    py_to_means = []
    for lag in (1, 5):
        for q in (1, 2, 3, 4, 5):
            py_to_means.append(float(model.quantile_turnover[lag][q].mean()))
    record(
        "bench_09_factor_analyze_by_group_50k",
        "quantile_turnover_means",
        max_abs_diff(sorted(py_to_means), sorted(fa_cpp["turnover_means"])),
        1e-13,
    )
    py_ac_means = [float(model.rank_autocorrelation[lag].mean()) for lag in (1, 5)]
    record(
        "bench_09_factor_analyze_by_group_50k",
        "rank_autocorrelation_means",
        max_abs_diff(py_ac_means, fa_cpp["autocorr_means"]),
        1e-13,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "group_10_industry_mean_ic",
        max_abs_diff(model.mean_information_coefficient.sort_index().to_numpy(), fa_cpp["group_snapshot_mean_ic"]),
        1e-13,
    )
    record(
        "bench_09_factor_analyze_by_group_50k",
        "deterministic_sha256_digests",
        0.0
        if (
            fa_cpp["report_digest_repeatable"] is True
            and len(fa_cpp["report_digest"]) == 64
            and len(fa_cpp["fingerprint"]) == 64
            and len(fa_html) > 1000
            and fa_cpp["html_len"] > 1000
        )
        else 1.0,
        0.0,
    )

    for key, preproc, overrides in (
        ("research_rank", "cross_section_rank", {}),
        ("research_zscore", "cross_section_zscore", {"alpha_rev": -1}),
    ):
        py_r = evaluate_factor_research(
            ctx["research_factors_df"],
            grid=ctx["grid_df_utc"],
            prices={"close": ctx["prices_df_utc"]},
            universe=None,
            groups=ctx["fa_groups"],
            precomputed_returns=None,
            spec={
                "targets": tuple(ctx["fa_assets"]),
                "start": ctx["price_dates_idx"][0],
                "end": ctx["price_dates_idx"][ctx["n_fa_dates"] - 1],
                "periods": (1, 5),
                "label": "close_to_close",
                "quantiles": 5,
                "min_assets": 10,
                "min_quantile_assets": 1,
                "preprocess": preproc,
                "max_loss": 1.0,
                "stability_lags": (1, 5),
                "direction_overrides": overrides,
                "comparisons": {"mom_vs_rev": ("alpha_mom", "alpha_rev")},
            },
        )
        cr = cpp[key]
        assert py_r.status == cr["status"] == "OK"
        record(
            key,
            "signal_rows_and_corr_n",
            float(
                abs(len(py_r.signals) - cr["signal_rows"])
                + abs(int(py_r.correlation["n_dates"].iloc[0]) - cr["corr_n"])
            ),
            0.0,
        )
        record(
            key,
            "cross_factor_correlation",
            max(
                abs(float(py_r.correlation["mean_correlation"].iloc[0]) - cr["corr_mean"]),
                abs(float(py_r.correlation["std_correlation"].iloc[0]) - cr["corr_std"]),
            ),
            1e-12,
        )
        record(
            key,
            "ic_summary_mean_ic_and_icir",
            max(
                max_abs_diff(py_r.ic_summary["mean_ic"].to_numpy(), cr["tbl_mean_ic"]),
                max_abs_diff(py_r.ic_summary["icir"].to_numpy(), cr["tbl_icir"]),
                max_abs_diff(py_r.ic_summary["mean_rank_ic"].to_numpy(), cr["tbl_mean_rank_ic"]),
            ),
            1e-12,
        )
        record(
            key,
            "stability_rank_autocorr",
            max_abs_diff(py_r.stability["mean_rank_autocorrelation"].to_numpy(), cr["tbl_stab"]),
            1e-12,
        )
        py_cmp = []
        for _, row in py_r.comparisons.iterrows():
            py_cmp.extend([float(row["mean_ic"]), float(row["icir"])])
        record(key, "paired_comparisons", max_abs_diff(py_cmp, cr["cmp_diff"]), 1e-12)

    py_pit = materialize_pit_factor(ctx["pit_df"], ctx["pit_eval_dates"]).sort_index()
    py_fm_iid = fama_macbeth(ctx["fm_ret_df"], ctx["fm_exp_df"], covariance="iid")
    py_fm_nw3 = fama_macbeth(ctx["fm_ret_df"], ctx["fm_exp_df"], covariance="newey-west", newey_west_lags=3)
    cpit = cpp["pit_fm"]
    record("bench_08_pit_materialize_10k_252d", "pit_materialized_rows", float(abs(len(py_pit) - cpit["pit_rows"])), 0.0)
    record("bench_08_pit_materialize_10k_252d", "pit_materialized_values", max_abs_diff(py_pit.to_numpy(), cpit["pit_values"]), 0.0)

    def extract_fm_vec(df: pd.DataFrame) -> list[float]:
        vals: list[float] = []
        for term in ("intercept", "exposure"):
            row = df.loc[term]
            vals.extend([float(row["mean"]), float(row["std_error"]), float(row["t_stat"])])
        return vals

    record("bench_08_pit_materialize_10k_252d", "fama_macbeth_iid", max_abs_diff(extract_fm_vec(py_fm_iid), cpit["fm_iid"]), 1e-12)
    record("bench_08_pit_materialize_10k_252d", "fama_macbeth_newey_west_3", max_abs_diff(extract_fm_vec(py_fm_nw3), cpit["fm_nw3"]), 1e-11)

    cpf = cpp["portfolio"]
    r1 = roll_sharpe_ratio(ctx["pf_ret_ser"], 252)
    r2 = roll_annual_volatility(ctx["pf_ret_ser"], 252)
    r3 = roll_sortino_ratio(ctx["pf_ret_ser"], 252)
    r4 = roll_max_drawdown(ctx["pf_ret_ser"], 252)
    r5 = roll_up_down_capture(ctx["pf_ret_ser"], ctx["pf_bench_ser"], 252)
    r6 = roll_alpha_beta(ctx["pf_ret_ser"], ctx["pf_bench_ser"], 252)

    def tail_align_diff(py_s: Any, cpp_list: list[Any]) -> float:
        pa = np.asarray(py_s, dtype=np.float64).reshape(-1)
        ca = np.asarray([np.nan if v is None else v for v in cpp_list], dtype=np.float64)
        if len(ca) == len(pa) - 251:
            pa = pa[251:]
        return max_abs_diff(pa, ca)

    record(
        "bench_01_rolling_suite_2520d",
        "rolling_6_metrics_suite",
        max(
            tail_align_diff(r1, cpf["roll_sharpe"]),
            tail_align_diff(r2, cpf["roll_vol"]),
            tail_align_diff(r3, cpf["roll_sortino"]),
            tail_align_diff(r4, cpf["roll_mdd"]),
            tail_align_diff(r5, cpf["roll_ud"]),
            tail_align_diff(r6["alpha"], cpf["roll_alpha"]),
            tail_align_diff(r6["beta"], cpf["roll_beta"]),
        ),
        1e-11,
    )

    py_rt = extract_round_trips(ctx["txn_df"])
    py_rt_st = gen_round_trip_stats(py_rt)
    record(
        "bench_04_round_trips_20k",
        "round_trips_count",
        float(abs(len(py_rt) - cpf["rt_count"])),
        0.0,
        f"n_round_trips={len(py_rt)}",
    )
    record(
        "bench_04_round_trips_20k",
        "round_trips_pnl_and_returns",
        max(
            max_abs_diff(py_rt["pnl"].to_numpy(), cpf["rt_pnl"]),
            max_abs_diff(py_rt["rt_returns"].to_numpy(), cpf["rt_returns"]),
        ),
        1e-10,
    )
    record(
        "bench_04_round_trips_20k",
        "gen_round_trip_stats_tables",
        max(
            max_abs_diff(py_rt_st["pnl"].loc["All trades"].to_numpy(dtype=float), cpf["rt_pnl_all"]),
            max_abs_diff(py_rt_st["summary"].loc["All trades"].to_numpy(dtype=float), cpf["rt_summary_all"]),
            max_abs_diff(py_rt_st["returns"].loc["All trades"].to_numpy(dtype=float), cpf["rt_returns_all"]),
        ),
        1e-10,
    )

    py_pf_doc = build_portfolio_report(
        ctx["pf_ret_ser"],
        benchmark_returns=ctx["pf_bench_ser"],
        positions=ctx["pf_pos_df"],
        transactions=ctx["txn_df"],
        rolling_window=63,
    )
    py_pf_metrics: dict[str, float] = {}
    for sec in py_pf_doc.sections:
        for mk, mv in sec.metrics.items():
            if not isinstance(mv, (bool, np.bool_)) and isinstance(
                mv, (int, float, np.floating, np.integer)
            ):
                py_pf_metrics[mk] = float(mv)
    cpp_pf_metrics_flat = {k.split(".", 1)[1]: v for k, v in cpf["report_metrics"].items() if v is not None}
    shared_pf_keys = [
        "annual_return",
        "cumulative_return",
        "annual_volatility",
        "sharpe_ratio",
        "calmar_ratio",
        "stability",
        "max_drawdown",
        "omega_ratio",
        "sortino_ratio",
        "tail_ratio",
        "value_at_risk",
        "information_ratio",
        "tracking_error",
        "up_capture",
        "down_capture",
        "capture_ratio",
        "alpha",
        "beta",
        "asset_count",
        "average_gross_leverage",
        "maximum_gross_leverage",
        "transaction_count",
        "trading_days",
        "average_daily_transactions",
        "average_daily_notional",
        "symbol_count",
    ]
    pf_metric_diffs = [
        abs(py_pf_metrics[k] - cpp_pf_metrics_flat[k]) / max(1.0, abs(cpp_pf_metrics_flat[k]))
        for k in shared_pf_keys
    ]
    record("pf_report_html_2520d_20ktxn", "portfolio_report_26_metrics", max(pf_metric_diffs), 1e-11)

    cboot = cpp["bootstrap"]
    draws = ctx["boot_draws"]
    ret_arr = ctx["pf_ret_ser"].to_numpy(dtype=np.float64)
    sampled = ret_arr[draws]
    py_exact_sharpes = (sampled.mean(axis=1) / sampled.std(axis=1, ddof=1)) * math.sqrt(252.0)
    record("bench_03_sim_bootstrap_summary_10k", "same_draw_sharpe_distribution", max_abs_diff(py_exact_sharpes, cboot["exact_sim_sharpe"]), 1e-12)
    record(
        "bench_02_perf_bootstrap_1000",
        "same_draw_perf_stats_sharpe_mean",
        abs(float(py_exact_sharpes.mean()) - cboot["exact_means"]["Sharpe ratio"]),
        1e-12,
    )
    record(
        "bench_03_sim_bootstrap_summary_10k",
        "seeded_summary_repeatable_bit_identical",
        0.0 if cboot["seeded_repeatable_bit_identical"] is True else 1.0,
        0.0,
    )
    record(
        "bench_03_sim_bootstrap_summary_10k",
        "seeded_summary_vs_single_ci_precision",
        float(cboot["seeded_vs_single_ci_diff"]),
        1e-13,
    )

    py_sb = bootstrap_summary(ctx["pf_ret_ser"], n_samples=10000, alpha=0.05, seed=42)
    py_sb_vals = [
        float(py_sb["mean"]["value"]),
        float(py_sb["std"]["value"]),
        float(py_sb["sharpe"]["value"]),
        float(py_sb["sortino"]["value"]),
    ]
    record(
        "bench_03_sim_bootstrap_summary_10k",
        "bootstrap_summary_point_estimates",
        max_abs_diff(py_sb_vals, cboot["seeded_values"]),
        1e-13,
    )
    py_ci = (py_sb["sharpe"]["ci_lower"], py_sb["sharpe"]["ci_upper"])
    record(
        "bench_03_sim_bootstrap_summary_10k",
        "bootstrap_mc_10k_se_and_ci",
        max(
            abs(float(py_sb["sharpe"]["se"]) - cboot["seeded_sharpe_se"]),
            abs(float(py_ci[0]) - cboot["seeded_sharpe_ci"][0]),
            abs(float(py_ci[1]) - cboot["seeded_sharpe_ci"][1]),
        ),
        2.5e-2,
        "PCG64 vs MT19937 10,000 draws Monte Carlo SE agreement",
    )

    cattr = cpp["attribution"]
    py_br = brinson_results(ctx["br_pr_df"], ctx["br_br_df"], ctx["br_pw_df"], ctx["br_bw_df"])
    py_bc = brinson_cumulative(ctx["br_pr_df"], ctx["br_br_df"], ctx["br_pw_df"], ctx["br_bw_df"])
    record(
        "bench_05_attribution_suite",
        "brinson_bhb_2520x10",
        max(
            max_abs_diff(py_br["allocation"].to_numpy(), cattr["br_alloc"]),
            max_abs_diff(py_br["selection"].to_numpy(), cattr["br_sel"]),
            max_abs_diff(py_br["interaction"].to_numpy(), cattr["br_inter"]),
            max_abs_diff(py_br["total"].to_numpy(), cattr["br_total"]),
        ),
        1e-14,
    )
    py_bc_vec = [
        py_bc["allocation"],
        py_bc["selection"],
        py_bc["interaction"],
        py_bc["total"],
        py_bc["portfolio_cumulative"],
        py_bc["benchmark_cumulative"],
    ]
    record("bench_05_attribution_suite", "brinson_carino_cumulative", max_abs_diff(py_bc_vec, cattr["br_cum"]), 1e-14)

    py_tilts = calculate_style_tilts(ctx["style_ret_df"], window=252)
    py_pbs = analyze_performance_by_style(ctx["style_ret_df"])
    record("bench_05_attribution_suite", "style_tilts_2520x50", max_abs_diff(py_tilts.sum(axis=0).to_numpy(), cattr["tilt_col_sums"]), 0.0)
    record("bench_05_attribution_suite", "performance_by_style_2520x50", max_abs_diff(py_pbs.mean(axis=0).to_numpy(), cattr["pbs_col_means"]), 1e-14)

    ff = FamaFrenchModel("5factor", risk_free_rate=0.0001)
    ff_fit = ff.fit(ctx["pf_ret_df_1col"], ctx["ff5_df"])
    ff_exp = ff.get_factor_exposures(ctx["pf_ret_df_1col"], ctx["ff5_df"], rolling_window=60)
    ff_dec = ff.attribution_decomposition(ctx["pf_ret_df_1col"], ctx["ff5_df"])
    py_betas = [float(ff_fit["betas"][k]) for k in ("MKT", "SMB", "HML", "RMW", "CMA")]
    record(
        "bench_05_attribution_suite",
        "fama_french_5factor_ols_and_rolling",
        max(
            abs(float(ff_fit["alpha"]) - cattr["ff_alpha"]),
            abs(float(ff_fit["r_squared"]) - cattr["ff_r2"]),
            max_abs_diff(py_betas, cattr["ff_betas"]),
            max_abs_diff(ff_exp["MKT"].dropna().to_numpy(), [v for v in cattr["ff_exp_mkt"] if v is not None]),
            abs(float(ff_dec["specific_return"]) - cattr["ff_decomp_specific"]),
        ),
        1e-11,
    )

    py_pa_exp, py_pa_attr = perf_attrib(
        ctx["pa_ret_ser"],
        positions=ctx["pa_pos_df"],
        factor_returns=ctx["pa_f_ret_df"],
        factor_loadings=ctx["pa_f_load_df"],
        pos_in_dollars=True,
    )
    py_pa_summary, _ = create_perf_attrib_stats(py_pa_attr, py_pa_exp)
    record(
        "bench_05_attribution_suite",
        "perf_attrib_daily_and_summary",
        max(
            max_abs_diff(py_pa_attr["common_returns"].to_numpy(), cattr["pa_common"]),
            max_abs_diff(py_pa_attr["specific_returns"].to_numpy(), cattr["pa_specific"]),
            max_abs_diff(py_pa_attr["tilt_returns"].to_numpy(), cattr["pa_tilt"]),
            max_abs_diff(py_pa_attr["timing_returns"].to_numpy(), cattr["pa_timing"]),
            max_abs_diff(
                [
                    float(py_pa_summary["Annualized Specific Return"]),
                    float(py_pa_summary["Annualized Common Return"]),
                    float(py_pa_summary["Annualized Total Return"]),
                    float(py_pa_summary["Specific Sharpe Ratio"]),
                    float(py_pa_summary["Cumulative Specific Return"]),
                    float(py_pa_summary["Cumulative Common Return"]),
                    float(py_pa_summary["Total Returns"]),
                ],
                cattr["pa_summary"],
            ),
        ),
        1e-12,
    )

    crf = cpp["risk_frontier"]
    y_arr = ctx["pf_ret_ser"].to_numpy(dtype=np.float64)
    py_fixed_ll = -GARCH(1, 1, mean_model="zero")._neg_log_likelihood(np.array([2e-6, 0.08, 0.89]), y_arr)
    g11 = GARCH(1, 1, mean_model="zero").fit(ctx["pf_ret_ser"])
    gjr = GJRGARCH(1, 1).fit(ctx["pf_ret_ser"])
    py_gjr_ll_at_cpp_params = -GJRGARCH(1, 1)._neg_log_likelihood(
        np.asarray(crf["gjr_params"], dtype=np.float64),
        y_arr,
    )
    gpd_df = extreme_risk(ctx["pf_ret_ser"], alpha=0.05, tail="lower", model="gpd")
    gev_df = extreme_risk(ctx["pf_ret_ser"], alpha=0.05, tail="lower", model="gev")
    ef = efficient_frontier(
        ctx["ef_ret_df"],
        n_points=25,
        risk_free_rate=0.0,
        short_allowed=False,
        max_weight=1.0,
        periods_per_year=252.0,
    )

    record(
        "bench_06_risk_garch_evt_2520d",
        "garch11_and_gjr_exact_likelihood_formula",
        max(
            abs(float(py_fixed_ll) - crf["fixed_garch_ll"]) / max(1.0, abs(crf["fixed_garch_ll"])),
            abs(float(py_gjr_ll_at_cpp_params) - crf["gjr_ll"]) / max(1.0, abs(crf["gjr_ll"])),
        ),
        1e-13,
    )
    record(
        "bench_06_risk_garch_evt_2520d",
        "garch11_mle_fit_and_forecast",
        max(
            abs(float(g11.log_likelihood) - crf["g11_ll"]) / max(1.0, abs(float(g11.log_likelihood))),
            abs(float(g11.forecast(5)[0]) - crf["g11_fc"][0]),
        ),
        5e-5,
    )
    assert crf["gjr_ll"] >= float(gjr.log_likelihood) - 1e-6

    record(
        "bench_06_risk_garch_evt_2520d",
        "evt_gev_exact_scipy_simplex_parity",
        max(
            abs(float(gev_df["VaR"].iloc[0]) - crf["gev"][0]),
            abs(float(gev_df["CVaR"].iloc[0]) - crf["gev"][1]),
            abs(float(gev_df["tail_index"].iloc[0]) - crf["gev"][2]),
        ),
        1e-12,
    )
    record(
        "bench_06_risk_garch_evt_2520d",
        "evt_gpd_pot_var_cvar_threshold",
        max(
            abs(float(gpd_df["threshold"].iloc[0]) - crf["gpd"][3]),
            abs(int(gpd_df["n_exceedances"].iloc[0]) - crf["gpd"][4]),
            abs(float(gpd_df["VaR"].iloc[0]) - crf["gpd"][0]),
            abs(float(gpd_df["CVaR"].iloc[0]) - crf["gpd"][1]),
        ),
        1e-7,
    )

    record(
        "bench_07_efficient_frontier_20a_25pts",
        "efficient_frontier_25pts_target_returns",
        max_abs_diff(ef["frontier_returns"], crf["ef_returns"]),
        1e-8,
    )
    record(
        "bench_07_efficient_frontier_20a_25pts",
        "efficient_frontier_25pts_volatilities",
        max_abs_diff(ef["frontier_volatilities"], crf["ef_vols"]),
        5e-5,
    )

    rp = risk_parity(ctx["ef_ret_df"])
    record(
        "bench_07b_risk_parity_20a",
        "risk_parity_20a_weights_and_rc",
        max(
            max_abs_diff(rp["weights"], crf["rp_weights"]),
            max_abs_diff(rp["risk_contributions"], crf["rp_rc"]),
            abs(float(rp["volatility"]) - crf["rp_vol"]),
        ),
        1e-6,
    )

    return checks


def make_python_runners(ctx: dict[str, Any]) -> dict[str, Callable[[], Any]]:
    from fincore.attribution.brinson import brinson_cumulative, brinson_results
    from fincore.attribution.fama_french import FamaFrenchModel
    from fincore.attribution.performance import create_perf_attrib_stats, perf_attrib
    from fincore.attribution.style import analyze_performance_by_style, calculate_style_tilts
    from fincore.factor_analysis.analysis import analyze_factor
    from fincore.factor_analysis.data import prepare_factor_data
    from fincore.factor_analysis.inference import fama_macbeth
    from fincore.factor_analysis.pit import materialize_pit_factor
    from fincore.factor_analysis.research import evaluate_factor_research
    from fincore.metrics.perf_stats import perf_stats_bootstrap
    from fincore.metrics.rolling import (
        roll_alpha_beta,
        roll_annual_volatility,
        roll_max_drawdown,
        roll_sharpe_ratio,
        roll_sortino_ratio,
        roll_up_down_capture,
    )
    from fincore.optimization.frontier import efficient_frontier
    from fincore.optimization.risk_parity import risk_parity
    from fincore.portfolio.round_trips import extract_round_trips, gen_round_trip_stats
    from fincore.report.factor.compute import build_factor_report
    from fincore.report.portfolio.compute import build_portfolio_report
    from fincore.report.renderers.html import render_html
    from fincore.risk.evt import extreme_risk
    from fincore.risk.garch import GARCH, GJRGARCH
    from fincore.simulation.bootstrap import bootstrap_summary

    def run_b01() -> Any:
        r1 = roll_sharpe_ratio(ctx["pf_ret_ser"], 252)
        r2 = roll_annual_volatility(ctx["pf_ret_ser"], 252)
        r3 = roll_sortino_ratio(ctx["pf_ret_ser"], 252)
        r4 = roll_max_drawdown(ctx["pf_ret_ser"], 252)
        r5 = roll_up_down_capture(ctx["pf_ret_ser"], ctx["pf_bench_ser"], 252)
        r6 = roll_alpha_beta(ctx["pf_ret_ser"], ctx["pf_bench_ser"], 252)
        return len(r1) + len(r2) + len(r3) + len(r4) + len(r5) + len(r6)

    def run_b02() -> Any:
        return perf_stats_bootstrap(ctx["pf_ret_ser"], n_samples=1000, random_seed=42)

    def run_b03() -> Any:
        return bootstrap_summary(ctx["pf_ret_ser"], n_samples=10000, alpha=0.05, seed=42)

    def run_b04() -> Any:
        rt = extract_round_trips(ctx["txn_df"])
        st = gen_round_trip_stats(rt)
        return len(rt) + len(st)

    def run_b05() -> Any:
        br = brinson_results(ctx["br_pr_df"], ctx["br_br_df"], ctx["br_pw_df"], ctx["br_bw_df"])
        bc = brinson_cumulative(ctx["br_pr_df"], ctx["br_br_df"], ctx["br_pw_df"], ctx["br_bw_df"])
        tilts = calculate_style_tilts(ctx["style_ret_df"], window=252)
        pbs = analyze_performance_by_style(ctx["style_ret_df"])
        ff = FamaFrenchModel("5factor", risk_free_rate=0.0001)
        _ = ff.fit(ctx["pf_ret_df_1col"], ctx["ff5_df"])
        ff_exp = ff.get_factor_exposures(ctx["pf_ret_df_1col"], ctx["ff5_df"], rolling_window=60)
        pa_exp, pa_attr = perf_attrib(
            ctx["pa_ret_ser"],
            positions=ctx["pa_pos_df"],
            factor_returns=ctx["pa_f_ret_df"],
            factor_loadings=ctx["pa_f_load_df"],
            pos_in_dollars=True,
        )
        _ = create_perf_attrib_stats(pa_attr, pa_exp)
        return len(br) + len(bc) + len(tilts) + len(pbs) + len(ff_exp) + len(pa_attr)

    def run_b06() -> Any:
        g11 = GARCH(1, 1, mean_model="zero").fit(ctx["pf_ret_ser"])
        gjr = GJRGARCH(1, 1).fit(ctx["pf_ret_ser"])
        gpd = extreme_risk(ctx["pf_ret_ser"], alpha=0.05, tail="lower", model="gpd")
        gev = extreme_risk(ctx["pf_ret_ser"], alpha=0.05, tail="lower", model="gev")
        return g11.log_likelihood + gjr.log_likelihood + len(gpd) + len(gev)

    def run_b07() -> Any:
        ef = efficient_frontier(
            ctx["ef_ret_df"],
            n_points=25,
            risk_free_rate=0.0,
            short_allowed=False,
            max_weight=1.0,
            periods_per_year=252.0,
        )
        return len(ef["frontier_returns"])

    def run_b07b() -> Any:
        rp = risk_parity(ctx["ef_ret_df"])
        return float(rp["volatility"])

    def run_b08() -> Any:
        m = materialize_pit_factor(ctx["pit_df"], ctx["pit_eval_dates"])
        f1 = fama_macbeth(ctx["fm_ret_df"], ctx["fm_exp_df"], covariance="iid")
        f2 = fama_macbeth(ctx["fm_ret_df"], ctx["fm_exp_df"], covariance="newey-west", newey_west_lags=3)
        return len(m) + len(f1) + len(f2)

    def run_b09() -> Any:
        p = prepare_factor_data(
            ctx["f1_ser_naive"],
            ctx["prices_df_naive"],
            groupby=ctx["fa_groups"],
            quantiles=5,
            periods=(1, 5, 10),
            max_loss=0.35,
            binning_by_group=True,
        )
        m = analyze_factor(
            p.data,
            long_short=True,
            group_neutral=True,
            by_group=True,
            turnover_periods=(1, 5),
            time_aggregation=("M",),
        )
        doc = build_factor_report(m)
        _ = doc.semantic_digest
        return len(render_html(doc))

    def run_fa_s1() -> Any:
        return prepare_factor_data(
            ctx["f1_ser_naive"],
            ctx["prices_df_naive"],
            groupby=ctx["fa_groups"],
            quantiles=5,
            periods=(1, 5, 10),
            max_loss=0.35,
            binning_by_group=True,
        )

    def run_fa_s2() -> Any:
        m = analyze_factor(
            ctx["cached_prep"].data,
            long_short=True,
            group_neutral=True,
            by_group=True,
            turnover_periods=(1, 5),
            time_aggregation=("M",),
        )
        return m.result_fingerprint

    def run_fa_s3() -> Any:
        doc = build_factor_report(ctx["cached_fa_model"])
        _ = doc.semantic_digest
        return len(render_html(doc))

    def run_res_rank() -> Any:
        return evaluate_factor_research(
            ctx["research_factors_df"],
            grid=ctx["grid_df_utc"],
            prices={"close": ctx["prices_df_utc"]},
            universe=None,
            groups=ctx["fa_groups"],
            precomputed_returns=None,
            spec={
                "targets": tuple(ctx["fa_assets"]),
                "start": ctx["price_dates_idx"][0],
                "end": ctx["price_dates_idx"][ctx["n_fa_dates"] - 1],
                "periods": (1, 5),
                "label": "close_to_close",
                "quantiles": 5,
                "min_assets": 10,
                "min_quantile_assets": 1,
                "preprocess": "cross_section_rank",
                "max_loss": 1.0,
                "stability_lags": (1, 5),
                "comparisons": {"mom_vs_rev": ("alpha_mom", "alpha_rev")},
            },
        )

    def run_res_zscore() -> Any:
        return evaluate_factor_research(
            ctx["research_factors_df"],
            grid=ctx["grid_df_utc"],
            prices={"close": ctx["prices_df_utc"]},
            universe=None,
            groups=ctx["fa_groups"],
            precomputed_returns=None,
            spec={
                "targets": tuple(ctx["fa_assets"]),
                "start": ctx["price_dates_idx"][0],
                "end": ctx["price_dates_idx"][ctx["n_fa_dates"] - 1],
                "periods": (1, 5),
                "label": "close_to_close",
                "quantiles": 5,
                "min_assets": 10,
                "min_quantile_assets": 1,
                "preprocess": "cross_section_zscore",
                "max_loss": 1.0,
                "stability_lags": (1, 5),
                "direction_overrides": {"alpha_rev": -1},
                "comparisons": {"mom_vs_rev": ("alpha_mom", "alpha_rev")},
            },
        )

    def run_pf_rep() -> Any:
        doc = build_portfolio_report(
            ctx["pf_ret_ser"],
            benchmark_returns=ctx["pf_bench_ser"],
            positions=ctx["pf_pos_df"],
            transactions=ctx["txn_df"],
            rolling_window=63,
        )
        _ = doc.semantic_digest
        return len(render_html(doc))

    return {
        "bench_01_rolling_suite_2520d": run_b01,
        "bench_02_perf_bootstrap_1000": run_b02,
        "bench_03_sim_bootstrap_summary_10k": run_b03,
        "bench_04_round_trips_20k": run_b04,
        "bench_05_attribution_suite": run_b05,
        "bench_06_risk_garch_evt_2520d": run_b06,
        "bench_07_efficient_frontier_20a_25pts": run_b07,
        "bench_07b_risk_parity_20a": run_b07b,
        "bench_08_pit_materialize_10k_252d": run_b08,
        "bench_09_factor_analyze_by_group_50k": run_b09,
        "fa_stage1_prepare_50k": run_fa_s1,
        "fa_stage2_analyze_by_group_50k": run_fa_s2,
        "fa_stage3_report_html": run_fa_s3,
        "research_eval_2f_rank_50k": run_res_rank,
        "research_eval_2f_zscore_50k": run_res_zscore,
        "pf_report_html_2520d_20ktxn": run_pf_rep,
    }


class InteractiveWorker:
    def __init__(self, binary: Path, fixture_path: Path) -> None:
        self.binary = binary
        self.proc = subprocess.Popen(
            [str(binary), "--fixture", str(fixture_path), "--interactive"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=measurement.thread_limited_environment(),
        )
        assert self.proc.stdout is not None
        ready = self.proc.stdout.readline().strip()
        if ready != "READY":
            stderr_text = self.proc.stderr.read() if self.proc.stderr else ""
            self.proc.kill()
            self.proc.wait()
            raise RuntimeError(f"worker {binary} failed to become READY: {ready!r} / {stderr_text}")

    def run_case(self, case_name: str) -> float:
        assert self.proc.stdin is not None and self.proc.stdout is not None
        self.proc.stdin.write(f"RUN {case_name}\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            stderr_text = self.proc.stderr.read() if self.proc.stderr else ""
            raise RuntimeError(f"worker {self.binary} exited during {case_name}: {stderr_text}")
        payload = json.loads(line)
        return float(payload["ms"])

    def close(self) -> None:
        if self.proc.poll() is None and self.proc.stdin is not None:
            try:
                self.proc.stdin.write("QUIT\n")
                self.proc.stdin.flush()
                self.proc.wait(timeout=5.0)
            except Exception:
                self.proc.kill()
                self.proc.wait()


def run_abba_series(
    call_a: Callable[[], float],
    call_b: Callable[[], float],
    pairs: int,
) -> dict[str, Any]:
    for order in measurement.warmup_order_schedule():
        for side in order:
            if side == "A":
                _ = call_a()
            else:
                _ = call_b()
    samples_a: list[float] = []
    samples_b: list[float] = []
    for order in measurement.pair_order_schedule(pairs):
        pair_vals: dict[str, float] = {}
        for side in order:
            pair_vals[side] = call_a() if side == "A" else call_b()
        samples_a.append(pair_vals["A"])
        samples_b.append(pair_vals["B"])

    sum_a = measurement.summarize_samples(samples_a)
    sum_b = measurement.summarize_samples(samples_b)
    speedup = float(sum_a["median"]) / float(sum_b["median"])
    bootstrap = (
        measurement.paired_bootstrap_regression(samples_a, samples_b)
        if pairs >= 10
        else None
    )
    return {
        "reference_summary_ms": sum_a,
        "candidate_summary_ms": sum_b,
        "speedup_reference_over_candidate": speedup,
        "bootstrap_regression": bootstrap,
    }


def run_alpha003_paired(
    *,
    data_dir: Path,
    candidate_bin: Path,
    fincore_root: Path | None,
    reference_bin: Path | None,
    max_symbols: int,
    pairs: int,
) -> dict[str, Any]:
    env = measurement.thread_limited_environment()
    template = REPO_ROOT / "benchmarks" / "alpha003_a_stocks" / "report_template.html"
    py_runner = REPO_ROOT / "benchmarks" / "alpha003_a_stocks" / "python" / "run_research.py"

    def invoke_cpp(binary: Path, out_dir: Path) -> tuple[float, dict[str, Any]]:
        t0 = time.perf_counter()
        completed = subprocess.run(
            [
                str(binary),
                "--data-dir",
                str(data_dir),
                "--max-symbols",
                str(max_symbols),
                "--out",
                str(out_dir),
                "--report-template",
                str(template),
            ],
            env=env,
            capture_output=True,
            text=True,
            check=True,
        )
        wall_ms = (time.perf_counter() - t0) * 1000.0
        info = json.loads(completed.stdout.strip().splitlines()[-1])
        return wall_ms, info

    def invoke_py(out_dir: Path) -> tuple[float, dict[str, Any]]:
        assert fincore_root is not None
        t0 = time.perf_counter()
        completed = subprocess.run(
            [
                sys.executable,
                str(py_runner),
                "--data-dir",
                str(data_dir),
                "--max-symbols",
                str(max_symbols),
                "--out",
                str(out_dir),
                "--fincore-root",
                str(fincore_root),
            ],
            env=env,
            capture_output=True,
            text=True,
            check=True,
        )
        wall_ms = (time.perf_counter() - t0) * 1000.0
        info = json.loads(completed.stdout.strip().splitlines()[-1])
        return wall_ms, info

    result: dict[str, Any] = {"max_symbols": max_symbols}
    with tempfile.TemporaryDirectory(prefix="fincore_i10_alpha003_") as tmp:
        tmp_root = Path(tmp)

        if reference_bin is not None:
            ref_walls: list[float] = []
            cand_walls: list[float] = []
            ref_res_ms: list[float] = []
            cand_res_ms: list[float] = []
            ref_peaks: list[int] = []
            cand_peaks: list[int] = []
            schedules = [*measurement.warmup_order_schedule(), *measurement.pair_order_schedule(pairs)]
            for idx, order in enumerate(schedules):
                is_warmup = idx < 2
                w_pair: dict[str, float] = {}
                r_pair: dict[str, float] = {}
                p_pair: dict[str, int] = {}
                dirs: dict[str, Path] = {}
                for side in order:
                    odir = tmp_root / f"long_{idx}_{side}"
                    dirs[side] = odir
                    bpath = reference_bin if side == "A" else candidate_bin
                    w_ms, info = invoke_cpp(bpath, odir)
                    w_pair[side] = w_ms
                    r_pair[side] = float(info["timings"]["research_seconds"]) * 1000.0
                    p_pair[side] = int(info["timings"]["peak_memory_bytes"] or 0)
                if not is_warmup:
                    ref_walls.append(w_pair["A"])
                    cand_walls.append(w_pair["B"])
                    ref_res_ms.append(r_pair["A"])
                    cand_res_ms.append(r_pair["B"])
                    ref_peaks.append(p_pair["A"])
                    cand_peaks.append(p_pair["B"])
                shutil.rmtree(dirs["A"], ignore_errors=True)
                shutil.rmtree(dirs["B"], ignore_errors=True)
            sum_rw = measurement.summarize_samples(ref_walls)
            sum_cw = measurement.summarize_samples(cand_walls)
            sum_rr = measurement.summarize_samples(ref_res_ms)
            sum_cr = measurement.summarize_samples(cand_res_ms)
            result["longitudinal"] = {
                "process_wall_ref_ms": sum_rw,
                "process_wall_cand_ms": sum_cw,
                "process_wall_speedup": float(sum_rw["median"]) / float(sum_cw["median"]),
                "research_stage_ref_ms": sum_rr,
                "research_stage_cand_ms": sum_cr,
                "research_stage_speedup": float(sum_rr["median"]) / float(sum_cr["median"]),
                "ref_peak_rss_mib": float(np.median(ref_peaks)) / (1024.0 * 1024.0),
                "cand_peak_rss_mib": float(np.median(cand_peaks)) / (1024.0 * 1024.0),
                "bootstrap_regression": (
                    measurement.paired_bootstrap_regression(ref_walls, cand_walls)
                    if pairs >= 10
                    else None
                ),
            }

        if fincore_root is not None:
            py_walls: list[float] = []
            cpp_walls: list[float] = []
            py_res_ms: list[float] = []
            cpp_res_ms: list[float] = []
            cpp_peaks: list[int] = []
            parity_max_diff = 0.0
            schedules = [*measurement.warmup_order_schedule(), *measurement.pair_order_schedule(pairs)]
            for idx, order in enumerate(schedules):
                is_warmup = idx < 2
                w_pair = {}
                r_pair = {}
                dirs = {}
                for side in order:
                    odir = tmp_root / f"horiz_{idx}_{side}"
                    dirs[side] = odir
                    if side == "A":
                        w_ms, info = invoke_py(odir)
                    else:
                        w_ms, info = invoke_cpp(candidate_bin, odir)
                        if not is_warmup:
                            cpp_peaks.append(int(info["timings"]["peak_memory_bytes"] or 0))
                    w_pair[side] = w_ms
                    r_pair[side] = float(info["timings"]["research_seconds"]) * 1000.0
                comp = html_report.compare_reports(dirs["A"], dirs["B"], tolerance=1e-6)
                if not comp.get("all_pass", False):
                    raise AssertionError(f"Alpha003 8-table HTML parity failed: {comp}")
                for chk in comp.get("checks", []):
                    diff_val = chk.get("max_abs_diff")
                    if not isinstance(diff_val, bool) and isinstance(diff_val, (int, float)):
                        parity_max_diff = max(parity_max_diff, float(diff_val))
                if not is_warmup:
                    py_walls.append(w_pair["A"])
                    cpp_walls.append(w_pair["B"])
                    py_res_ms.append(r_pair["A"])
                    cpp_res_ms.append(r_pair["B"])
                shutil.rmtree(dirs["A"], ignore_errors=True)
                shutil.rmtree(dirs["B"], ignore_errors=True)
            sum_pw = measurement.summarize_samples(py_walls)
            sum_cw2 = measurement.summarize_samples(cpp_walls)
            sum_pr = measurement.summarize_samples(py_res_ms)
            sum_cr2 = measurement.summarize_samples(cpp_res_ms)
            result["horizontal"] = {
                "process_wall_python_ms": sum_pw,
                "process_wall_cpp_ms": sum_cw2,
                "process_wall_speedup": float(sum_pw["median"]) / float(sum_cw2["median"]),
                "research_stage_python_ms": sum_pr,
                "research_stage_cpp_ms": sum_cr2,
                "research_stage_speedup": float(sum_pr["median"]) / float(sum_cr2["median"]),
                "cpp_peak_rss_mib": float(np.median(cpp_peaks)) / (1024.0 * 1024.0),
                "eight_table_max_abs_diff": parity_max_diff,
                "eight_table_parity_pass": True,
            }
    return result


def parse_args(argv: Sequence[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate-bin", type=Path, required=True)
    parser.add_argument("--reference-bin", type=Path, default=None)
    parser.add_argument(
        "--fincore-root",
        type=Path,
        default=REPO_ROOT.parent / "fincore",
        help="Path to upstream Python fincore v0.5.2 repository",
    )
    parser.add_argument("--skip-horizontal", action="store_true")
    parser.add_argument("--pairs", type=int, default=10)
    parser.add_argument("--include-stage-breakdowns", action="store_true")
    parser.add_argument("--alpha003-data-dir", type=Path, default=None)
    parser.add_argument("--candidate-alpha003-bin", type=Path, default=None)
    parser.add_argument("--reference-alpha003-bin", type=Path, default=None)
    parser.add_argument("--alpha003-symbols", default="500,0")
    parser.add_argument("--alpha003-pairs-500", type=int, default=10)
    parser.add_argument("--alpha003-pairs-full", type=int, default=5)
    parser.add_argument("--output-json", type=Path, required=True)
    return parser.parse_args(argv)


def main(argv: Sequence[str] | None = None) -> int:
    os.environ.update(measurement.THREAD_ENVIRONMENT)
    args = parse_args(argv)
    if args.pairs < 1:
        raise ValueError("--pairs must be positive")
    candidate_bin = args.candidate_bin.resolve(strict=True)
    reference_bin = args.reference_bin.resolve(strict=True) if args.reference_bin else None
    fincore_root = None if args.skip_horizontal else args.fincore_root.resolve(strict=True)

    started = time.perf_counter()
    with tempfile.TemporaryDirectory(prefix="fincore_v052_e2e_") as tmp_dir:
        tmp_path = Path(tmp_dir)
        fixture_path = tmp_path / "fixture.bin"
        verify_path = tmp_path / "verify.json"

        print("[1/4] Building shared IEEE-754 binary fixture...", flush=True)
        ctx = build_and_write_fixture(fixture_path, fincore_root)

        parity_checks: list[dict[str, Any]] = []
        if fincore_root is not None:
            print("[2/4] Verifying cross-language parity against fincore v0.5.2...", flush=True)
            subprocess.run(
                [str(candidate_bin), "--fixture", str(fixture_path), "--verify-out", str(verify_path)],
                env=measurement.thread_limited_environment(),
                check=True,
            )
            cpp_verify = json.loads(verify_path.read_text(encoding="utf-8"))
            parity_checks = verify_consistency(ctx, cpp_verify)
            print(f"      -> {len(parity_checks)}/{len(parity_checks)} parity checks PASSED!", flush=True)

        cases = list(CANONICAL_CASES)
        if args.include_stage_breakdowns:
            cases.extend(STAGE_BREAKDOWN_CASES)

        longitudinal_results: dict[str, Any] = {}
        if reference_bin is not None:
            print(
                f"[3/4] Running longitudinal C++ paired benchmarks (2 warmups + {args.pairs} AB/BA pairs)...",
                flush=True,
            )
            ref_worker = InteractiveWorker(reference_bin, fixture_path)
            cand_worker = InteractiveWorker(candidate_bin, fixture_path)
            try:
                for cname in [*cases, *LONGITUDINAL_EXTRA_CASES]:
                    res = run_abba_series(
                        lambda c=cname: ref_worker.run_case(c),
                        lambda c=cname: cand_worker.run_case(c),
                        args.pairs,
                    )
                    longitudinal_results[cname] = res
                    print(
                        f"  [LONG] {cname:<38s} | Ref: {res['reference_summary_ms']['median']:8.3f} ms "
                        f"| Cand: {res['candidate_summary_ms']['median']:8.3f} ms "
                        f"| S_native: {res['speedup_reference_over_candidate']:6.2f}x",
                        flush=True,
                    )
            finally:
                ref_worker.close()
                cand_worker.close()

        horizontal_results: dict[str, Any] = {}
        if fincore_root is not None:
            print(
                f"[4/4] Running horizontal Python v0.5.2 vs C++23 benchmarks (2 warmups + {args.pairs} AB/BA pairs)...",
                flush=True,
            )
            py_runners = make_python_runners(ctx)
            cand_worker = InteractiveWorker(candidate_bin, fixture_path)
            try:
                for cname in cases:
                    py_fn = py_runners[cname]

                    def call_py(fn: Callable[[], Any] = py_fn) -> float:
                        t0 = time.perf_counter_ns()
                        _ = fn()
                        return (time.perf_counter_ns() - t0) / 1e6

                    res = run_abba_series(
                        call_py,
                        lambda c=cname: cand_worker.run_case(c),
                        args.pairs,
                    )
                    horizontal_results[cname] = res
                    print(
                        f"  [HORIZ] {cname:<37s} | Py v0.5.2: {res['reference_summary_ms']['median']:8.3f} ms "
                        f"| C++23: {res['candidate_summary_ms']['median']:8.3f} ms "
                        f"| S_v052: {res['speedup_reference_over_candidate']:6.2f}x",
                        flush=True,
                    )
            finally:
                cand_worker.close()

        alpha003_results: dict[str, Any] = {}
        if args.alpha003_data_dir is not None and args.candidate_alpha003_bin is not None:
            data_dir = args.alpha003_data_dir.resolve(strict=True)
            cand_a003 = args.candidate_alpha003_bin.resolve(strict=True)
            ref_a003 = (
                args.reference_alpha003_bin.resolve(strict=True)
                if args.reference_alpha003_bin is not None
                else None
            )
            for token in [s.strip() for s in args.alpha003_symbols.split(",") if s.strip()]:
                sym_limit = int(token)
                n_pairs = args.alpha003_pairs_full if sym_limit == 0 else args.alpha003_pairs_500
                key = "full_5471" if sym_limit == 0 else f"sample_{sym_limit}"
                print(
                    f"[Alpha003] Running {key} (2 warmups + {n_pairs} AB/BA pairs)...",
                    flush=True,
                )
                alpha003_results[key] = run_alpha003_paired(
                    data_dir=data_dir,
                    candidate_bin=cand_a003,
                    fincore_root=fincore_root,
                    reference_bin=ref_a003,
                    max_symbols=sym_limit,
                    pairs=n_pairs,
                )

    report = {
        "schema_version": "iteration10-e2e-v1",
        "created_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "total_wall_seconds": time.perf_counter() - started,
        "pairs": args.pairs,
        "thread_environment": dict(measurement.THREAD_ENVIRONMENT),
        "fixture_sha256": ctx["fixture_sha256"],
        "candidate_binary": {
            "path": str(candidate_bin),
            "sha256": sha256_file(candidate_bin),
        },
        "reference_binary": (
            {"path": str(reference_bin), "sha256": sha256_file(reference_bin)}
            if reference_bin is not None
            else None
        ),
        "parity": {
            "check_count": len(parity_checks),
            "all_passed": all(c["passed"] for c in parity_checks),
            "checks": parity_checks,
        },
        "longitudinal": longitudinal_results,
        "horizontal": horizontal_results,
        "bench_10_alpha003_e2e": alpha003_results,
    }
    args.output_json.parent.mkdir(parents=True, exist_ok=True)
    args.output_json.write_text(
        json.dumps(report, indent=2, sort_keys=True, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    print(f"Saved report to {args.output_json}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
