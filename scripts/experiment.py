"""Runs an experiment through the HTTP API and reports it.

  python scripts/experiment.py run <config.json> <out.csv> --vary PATH --values A B C --seeds N
  python scripts/experiment.py report <out.csv>
  python scripts/experiment.py plot <out.svg> --csv A.csv B.csv --labels A B --metrics M1 M2

`run` takes every value with the same N seeds: the config's own seed and the
ones after it. The server (market-simulator) must be running. It simulates one
config at a time, so several servers on different ports finish sooner:
--url http://127.0.0.1:8080 http://127.0.0.1:8081. Runs that are already in
the CSV are skipped, so an interrupted experiment can go on.

`report` prints the mean of every metric with its 95% interval, and the
difference from the first value, paired by seed.

`plot` draws one panel per metric, one line per CSV, with the 95% intervals.
It needs matplotlib; the rest needs only the standard library.
"""

import argparse
import copy
import csv
import json
import math
import queue
import re
import statistics
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

QUALITY = [
    "time_weighted_spread_ticks",
    "effective_spread_bps",
    "realized_spread_bps",
    "price_efficiency_rmse",
    "realized_volatility",
]
AGENT = ["pnl_mean", "volume", "fees_paid", "markout_1s_ticks"]

# Student t, 97.5% quantile, for 1 to 19 degrees of freedom
T975 = [
    12.7062, 4.3027, 3.1824, 2.7764, 2.5706, 2.4469, 2.3646, 2.3060, 2.2622, 2.2281,
    2.2010, 2.1788, 2.1604, 2.1448, 2.1314, 2.1199, 2.1098, 2.1009, 2.0930,
]  # fmt: skip


# --- run ----------------------------------------------------------------------


def with_value(config, path, value):
    """A copy of config with the field at a path like populations[2].count set."""
    keys = [int(k) if k.isdigit() else k for k in re.findall(r"\w+", path)]
    out = copy.deepcopy(config)
    parent = out
    for key in keys[:-1]:
        parent = parent[key]
    parent[keys[-1]]  # a path that doesn't exist is an error, not a new field
    parent[keys[-1]] = value
    return out


def call(url, body=None):
    data = None if body is None else json.dumps(body).encode()
    request = urllib.request.Request(url, data, {"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=60) as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        raise RuntimeError(f"{url}: {error.read().decode()}") from None


def simulate(url, config):
    run = f"{url}/api/simulations/{call(f'{url}/api/simulations', config)['run_id']}"
    while (status := call(run))["status"] != "completed":
        if status["status"] in ("failed", "cancelled"):
            raise RuntimeError(f"run {status['status']}: {status.get('error')}")
        time.sleep(0.5)
    buckets = -(-config["horizon_ns"] // config["base_interval_ns"])
    return call(f"{run}/result?from={buckets}")  # the summary, without the series


def to_row(value, seed, result):
    row = {"value": value, "seed": seed}
    row |= {key: result["market_quality"][key] for key in QUALITY}
    for agent in result["agents"]:
        for key in AGENT:
            row[f"{agent['type']}.{key}"] = agent[key] if agent["count"] > 0 else ""
    return row


def read_rows(path):
    if not path.exists():
        return []
    with path.open(newline="") as f:
        return list(csv.DictReader(f))


def write_rows(path, rows):
    rows = sorted(rows, key=lambda r: (float(r["value"]), int(r["seed"])))
    with path.open("w", newline="") as f:
        writer = csv.DictWriter(f, rows[0].keys(), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def run(args):
    config = json.loads(args.config.read_text())
    rows = read_rows(args.csv)
    done = {(float(r["value"]), int(r["seed"])) for r in rows}
    jobs = queue.Queue()
    for seed in range(config["seed"], config["seed"] + args.seeds):
        for value in args.values:
            if (float(value), seed) not in done:
                jobs.put((value, seed))
    total = jobs.qsize()
    lock = threading.Lock()
    errors = []

    def work(url):
        while not errors:
            try:
                value, seed = jobs.get_nowait()
            except queue.Empty:
                return
            try:
                result = simulate(url, {**with_value(config, args.vary, value), "seed": seed})
            except Exception as error:  # stop the other workers too
                errors.append(f"value {value}, seed {seed}: {error}")
                return
            with lock:
                rows.append(to_row(value, seed, result))
                write_rows(args.csv, rows)
                print(
                    f"value {value}, seed {seed} done, {jobs.qsize()} of {total} waiting",
                    flush=True,
                )

    workers = [threading.Thread(target=work, args=(url.rstrip("/"),)) for url in args.url]
    for worker in workers:
        worker.start()
    for worker in workers:
        worker.join()
    if errors:
        sys.exit("\n".join(errors))


# --- report ---------------------------------------------------------------------


def estimate(xs):
    """Mean and half width of its 95% interval."""
    if len(xs) < 2:
        return (xs[0] if xs else math.nan), math.nan
    return statistics.mean(xs), T975[len(xs) - 2] * statistics.stdev(xs) / math.sqrt(len(xs))


def table(rows):
    """{metric: {value: {seed: number}}}, adverse selection included."""
    out = {}
    for row in rows:
        row = dict(row)
        value, seed = float(row.pop("value")), int(row.pop("seed"))
        row["adverse_selection_bps"] = float(row["effective_spread_bps"]) - float(
            row["realized_spread_bps"]
        )
        for metric, x in row.items():
            if x != "":
                out.setdefault(metric, {}).setdefault(value, {})[seed] = float(x)
    return out


def report(args):
    metrics = table(read_rows(args.csv))
    values = sorted({v for by_value in metrics.values() for v in by_value})
    print("| Metric | " + " | ".join(f"{v:g}" for v in values) + " |")
    print("|---" * (len(values) + 1) + "|")
    for metric, by_value in metrics.items():
        first = by_value.get(values[0], {})
        cells, differences = [], []
        for v in values:
            runs = by_value.get(v, {})
            mean, half = estimate(list(runs.values()))
            cells.append("-" if not runs else f"{mean:,.4g} ± {half:,.2g}")
            paired = [runs[s] - first[s] for s in runs if s in first]
            mean, half = estimate(paired)
            clear = "" if not abs(mean) > half else " *"
            differences.append(
                "-" if v == values[0] or not paired else f"{mean:+,.4g} ± {half:,.2g}{clear}"
            )
        print(f"| {metric} | " + " | ".join(cells) + " |")
        print(f"| ... from {values[0]:g} | " + " | ".join(differences) + " |")
    print("\nMean ± 95% interval. * the interval of the paired difference leaves out zero.")


# --- plot -----------------------------------------------------------------------

COLORS = ["#257de0", "#f47230", "#00b894"]
TITLES = {
    "time_weighted_spread_ticks": "Quoted spread, ticks",
    "effective_spread_bps": "Effective spread, bps",
    "realized_spread_bps": "Realized spread, bps",
    "adverse_selection_bps": "Adverse selection, bps",
    "price_efficiency_rmse": "Distance of the price from V, ticks",
    "market_maker.pnl_mean": "P&L per market maker, thousands",
    "market_maker.volume": "Market makers' volume, thousands of lots",
    "market_maker.markout_1s_ticks": "Market makers' 1 s markout, ticks",
    "informed.markout_1s_ticks": "Informed traders' 1 s markout, ticks",
}


def plot(args):
    import matplotlib

    matplotlib.use("svg")
    # Same input, same file: no random ids and no date
    matplotlib.rcParams |= {"svg.hashsalt": "si", "font.size": 9, "axes.titlesize": 10}
    import matplotlib.pyplot as plt

    data = [table(read_rows(path)) for path in args.csv]
    columns = min(3, len(args.metrics))
    lines = math.ceil(len(args.metrics) / columns)
    figure, axes = plt.subplots(
        lines, columns, figsize=(3.4 * columns, 2.7 * lines + 0.7), squeeze=False
    )
    for axis in axes.flat[len(args.metrics) :]:
        axis.remove()
    for axis, metric in zip(axes.flat, args.metrics):
        title = TITLES.get(metric, metric)
        ticks = sorted({x for metrics in data for x in metrics[metric]})
        scale = 1000 if "thousands" in title else 1
        for metrics, label, color in zip(data, args.labels, COLORS):
            by_value = metrics[metric]
            xs = sorted(by_value)
            points = [estimate(list(by_value[x].values())) for x in xs]
            axis.errorbar(
                xs,
                [mean / scale for mean, _ in points],
                [half / scale for _, half in points],
                color=color,
                label=label,
                linewidth=2,
                marker="o",
                markersize=5,
                elinewidth=1.2,
                capsize=3,
            )
        axis.set_title(title, loc="left", color="#191919")
        axis.set_xticks(ticks)
        axis.set_xlabel(args.xlabel, color="#666666")
        if axis.dataLim.y0 >= 0:
            axis.set_ylim(bottom=0)
        axis.grid(axis="y", color="#e7e7e7", linewidth=0.8)
        axis.tick_params(colors="#666666", length=0)
        axis.spines[["top", "right", "left"]].set_visible(False)
        axis.spines["bottom"].set_color("#c2c2c2")
    if len(data) > 1:
        handles, labels = axes.flat[0].get_legend_handles_labels()
        figure.legend(handles, labels, loc="upper left", ncols=len(data), frameon=False)
    figure.tight_layout(rect=(0, 0, 1, 0.94 if len(data) > 1 else 1))
    figure.savefig(args.svg, metadata={"Date": None}, facecolor="white")


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    commands = parser.add_subparsers(required=True)
    p = commands.add_parser("run")
    p.add_argument("config", type=Path)
    p.add_argument("csv", type=Path)
    p.add_argument("--vary", required=True, help="field to change, e.g. populations[2].count")
    p.add_argument("--values", required=True, nargs="+", type=json.loads)
    p.add_argument("--seeds", type=int, default=10, choices=range(1, 21), metavar="1..20")
    p.add_argument("--url", nargs="+", default=["http://127.0.0.1:8080"])
    p.set_defaults(func=run)
    p = commands.add_parser("report")
    p.add_argument("csv", type=Path)
    p.set_defaults(func=report)
    p = commands.add_parser("plot")
    p.add_argument("svg", type=Path)
    p.add_argument("--csv", required=True, nargs="+", type=Path)
    p.add_argument("--labels", nargs="+", default=[""])
    p.add_argument("--metrics", required=True, nargs="+")
    p.add_argument("--xlabel", default="")
    p.set_defaults(func=plot)
    args = parser.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
