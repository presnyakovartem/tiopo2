#!/usr/bin/env python3
"""Validate independent benchmark trials and export a standalone statistical report."""

import argparse
import csv
import html
import io
import json
import math
from pathlib import Path
import random
import re
import statistics
import sys


IMPLEMENTATIONS = ("map", "unordered_map")
SCENARIOS = ("read", "update", "mixed")
SUPPORTED_SIZES = (1024, 16384, 50000, 100000)
LEGACY_SIZES = (1024, 16384)
PHASES = ("warmup", "measurement", "teardown")
PERCENTILES = (0.5, 0.75, 0.9, 0.95, 0.99)
LABELS = {"map": "std::map", "unordered_map": "std::unordered_map",
          "read": "Чтение", "update": "Обновление", "mixed": "80% чтения / 20% обновления"}
COLORS = {"map": "#3155b9", "unordered_map": "#be4a19"}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sizes_from_manifest(manifest):
    configuration = manifest.get("configuration", {})
    require(isinstance(configuration, dict), "manifest.configuration must be an object")
    sizes = configuration.get("sizes", LEGACY_SIZES)
    require(isinstance(sizes, (list, tuple)) and bool(sizes),
            "manifest.configuration.sizes must be a nonempty list")
    require(all(isinstance(size, int) and not isinstance(size, bool)
                and size in SUPPORTED_SIZES for size in sizes),
            f"manifest.configuration.sizes must contain supported sizes: {SUPPORTED_SIZES}")
    require(len(set(sizes)) == len(sizes), "manifest.configuration.sizes contains duplicates")
    return tuple(sorted(sizes))


def case_keys(sizes):
    return {(implementation, scenario, size) for implementation in IMPLEMENTATIONS
            for scenario in SCENARIOS for size in sizes}


def number(value, context, *, positive=False):
    require(isinstance(value, (int, float)) and not isinstance(value, bool)
            and math.isfinite(value) and (value > 0 if positive else value >= 0), context)
    return value


def percentile(values, probability):
    """Linear interpolation at (n - 1) * p, matching the documented report method."""
    ordered = sorted(values)
    position = (len(ordered) - 1) * probability
    low = math.floor(position)
    high = math.ceil(position)
    return ordered[low] + (ordered[high] - ordered[low]) * (position - low)


def describe(values):
    require(bool(values), "No statistical observations")
    return {"count": len(values), "min": min(values), "max": max(values),
            "mean": statistics.mean(values),
            "standard_deviation": statistics.stdev(values) if len(values) > 1 else 0.0,
            **{"p" + str(round(probability * 100)): percentile(values, probability)
               for probability in PERCENTILES}}


def paired_comparison(map_values, hash_values, seed):
    ratios = [left / right for left, right in zip(map_values, hash_values)]
    rng = random.Random(seed)
    estimates = [statistics.median(rng.choices(ratios, k=len(ratios))) for _ in range(2000)]
    return {"paired_trials": len(ratios), "statistic": "median of paired map/unordered_map ratios",
            "median_ratio": statistics.median(ratios),
            "bootstrap_95_ci": [percentile(estimates, 0.025), percentile(estimates, 0.975)],
            "bootstrap_resamples": 2000, "bootstrap_seed": seed}


def load_trials(directory, allow_partial):
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    require(manifest.get("schema_version") == 1, "Unsupported manifest schema")
    sizes = sizes_from_manifest(manifest)
    expected_cases = case_keys(sizes)
    case_count = len(expected_cases)
    expected = manifest.get("trials")
    require(isinstance(expected, int) and expected > 0, "manifest.trials must be positive")
    records = manifest.get("runs", [])
    require(isinstance(records, list), "manifest.runs must be a list")
    run_records = {record["trial"]: record for record in records}
    require(len(run_records) == len(records), "Duplicate trial in manifest.runs")
    trials = []
    observations = []
    seen_trials = set()
    phase_operations = None
    machine_configuration = None
    for path in sorted(directory.glob("trial-*.json")):
        trial = json.loads(path.read_text(encoding="utf-8"))
        trial_id = trial.get("trial")
        require(isinstance(trial_id, int) and 0 <= trial_id < expected,
                f"{path.name}: invalid trial identifier")
        require(trial_id not in seen_trials, f"Duplicate trial {trial_id}")
        seen_trials.add(trial_id)
        require(trial.get("schema_version") == 1, f"{path.name}: unsupported schema")
        require(trial.get("seed") == manifest.get("seed"), f"{path.name}: inconsistent seed")
        require(trial.get("logical_width") == 8, f"{path.name}: logical operation must use 8 keys")
        require(trial.get("clock", {}).get("is_steady") is True,
                f"{path.name}: non-monotonic clock")
        machine = trial.get("machine", {})
        require(len(machine.get("affinity_cpus", [])) == 1,
                f"{path.name}: benchmark must be pinned to one CPU")
        require(machine.get("cpu_started") == machine.get("cpu_finished") == machine["affinity_cpus"][0],
                f"{path.name}: benchmark migrated or CPU affinity differs")
        if manifest.get("cpu") is not None:
            require(machine["cpu_started"] == manifest["cpu"], f"{path.name}: CPU differs from manifest")
        current_machine = {key: machine.get(key) for key in ("compiler", "kernel", "architecture", "affinity_cpus")}
        if machine_configuration is None:
            machine_configuration = current_machine
        require(current_machine == machine_configuration, f"{path.name}: machine configurations differ")
        phases = trial.get("phase_operations", {})
        require(set(phases) == set(PHASES), f"{path.name}: phase counters missing")
        require(all(isinstance(phases[phase], int) and phases[phase] > 0 for phase in PHASES),
                f"{path.name}: invalid phase operation counts")
        if phase_operations is None:
            phase_operations = phases
        require(phases == phase_operations, f"{path.name}: trial configurations differ")
        number(trial.get("wall_time_ns"), f"{path.name}: invalid wall time", positive=True)
        number(trial.get("cpu_time_ns"), f"{path.name}: invalid CPU time")
        overhead = trial.get("overhead", {})
        require(len(overhead.get("samples_ns_per_op", [])) >= 100,
                f"{path.name}: overhead calibration needs at least 100 samples")
        for value in overhead["samples_ns_per_op"]:
            number(value, f"{path.name}: invalid overhead sample")
        for key in ("min_ns_per_op", "median_ns_per_op", "timer_pair_ns_median"):
            number(overhead.get(key), f"{path.name}: invalid overhead.{key}")
        seen_cases = set()
        order_indices = set()
        for observation in trial.get("observations", []):
            key = (observation.get("implementation"), observation.get("scenario"), observation.get("size"))
            require(key in expected_cases and key not in seen_cases,
                    f"{path.name}: unexpected or duplicate case {key}")
            seen_cases.add(key)
            order = observation.get("order_index")
            require(isinstance(order, int) and order not in order_indices,
                    f"{path.name}: invalid or duplicate observation order")
            order_indices.add(order)
            require(observation.get("correct") is True
                    and observation.get("checksum") == observation.get("expected_checksum"),
                    f"{path.name}: correctness check failed for {key}")
            for field in ("setup_ns", "destruction_ns", "wall_time_ns"):
                number(observation.get(field), f"{path.name}: invalid {field}")
            for phase in PHASES:
                counters = observation.get("phases", {}).get(phase, {})
                require(counters.get("operations") == phases[phase],
                        f"{path.name}: phase operation counts differ for {key}/{phase}")
                accesses = counters.get("key_accesses")
                require(accesses == counters["operations"] * 8,
                        f"{path.name}: wrong key access count for {key}/{phase}")
                reads, writes = counters.get("read_accesses"), counters.get("write_accesses")
                require(isinstance(reads, int) and isinstance(writes, int)
                        and reads >= 0 and writes >= 0 and reads + writes == accesses,
                        f"{path.name}: read/write counters do not add up")
                if key[1] == "read":
                    require(writes == 0, f"{path.name}: read scenario performs writes")
                elif key[1] == "update":
                    require(reads == 0, f"{path.name}: update scenario performs reads")
                else:
                    require(abs(writes / accesses - 0.2) < 0.01,
                            f"{path.name}: mixed scenario is not 80/20")
                number(counters.get("elapsed_ns"),
                       f"{path.name}: invalid latency for {key}/{phase}", positive=True)
            batches = observation.get("batches", [])
            require(bool(batches), f"{path.name}: no measured batches")
            require({batch.get("index") for batch in batches} == set(range(len(batches))),
                    f"{path.name}: missing or duplicate batch indices")
            require(sum(batch.get("operations", 0) for batch in batches) == phases["measurement"],
                    f"{path.name}: batch counts do not match measurement phase")
            for batch in batches:
                require(batch.get("operations") == trial.get("batch_operations"),
                        f"{path.name}: inconsistent batch size")
                number(batch.get("elapsed_ns"), f"{path.name}: invalid batch elapsed time", positive=True)
                number(batch.get("ns_per_op"), f"{path.name}: invalid batch latency", positive=True)
                number(batch.get("started_ns"), f"{path.name}: invalid batch timestamp")
                require(math.isclose(batch["ns_per_op"], batch["elapsed_ns"] / batch["operations"],
                                     rel_tol=1e-6, abs_tol=1e-6),
                        f"{path.name}: invalid batch normalization")
            require(math.isclose(sum(batch["elapsed_ns"] for batch in batches),
                                 observation["phases"]["measurement"]["elapsed_ns"], rel_tol=1e-9),
                    f"{path.name}: measurement phase must sum timed batches, excluding bookkeeping")
            samples = observation.get("latency_samples", [])
            stride = trial.get("latency_sample_stride")
            require(isinstance(stride, int) and stride > 0, f"{path.name}: invalid latency sampling stride")
            require(len(samples) == len(range(0, phases["measurement"], stride)),
                    f"{path.name}: incomplete individual latency samples")
            require([sample.get("operation_index") for sample in samples] ==
                    list(range(0, phases["measurement"], stride)),
                    f"{path.name}: invalid individual operation indices")
            for sample in samples:
                number(sample.get("started_ns"), f"{path.name}: invalid sample timestamp")
                number(sample.get("elapsed_ns"), f"{path.name}: invalid sampled operation latency", positive=True)
            observation = dict(observation, trial=trial_id,
                               mean_ns_per_op=observation["phases"]["measurement"]["elapsed_ns"]
                               / phases["measurement"])
            observations.append(observation)
        require(seen_cases == expected_cases, f"{path.name}: expected all {case_count} cases")
        require(order_indices == set(range(case_count)),
                f"{path.name}: observation order must be 0..{case_count - 1}")
        trials.append(trial)
    require(bool(trials), "No trial-*.json files found")
    trials.sort(key=lambda trial: trial["trial"])
    image_ids = [record.get("image_id") for record in records]
    unique_images = all(image_ids) and len(image_ids) == expected and len(set(image_ids)) == expected
    complete = (len(trials) == expected and expected >= 100 and unique_images
                and manifest.get("status") == "passed"
                and set(run_records) == seen_trials)
    if not allow_partial:
        require(complete, "Final report requires at least 100 complete successful independent trials; "
                          "use --allow-partial only for an explicitly labelled smoke report")
        require(all(image_ids) and len(set(image_ids)) == expected,
                "Final series requires a distinct Docker image per independent trial")
    return manifest, trials, observations, complete, run_records


def make_charts(directory, groups, trials, sizes):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError as error:
        raise ValueError("Report generation requires matplotlib: install python3-matplotlib "
                         "or use the benchmark Docker image") from error
    matplotlib.rcParams.update({"svg.fonttype": "none", "font.size": 10,
                                "axes.spines.top": False, "axes.spines.right": False,
                                "axes.grid": True, "grid.alpha": 0.2,
                                "figure.facecolor": "white", "svg.hashsalt": "dentobase-lab3"})
    chart_dir = directory / "charts"
    chart_dir.mkdir(exist_ok=True)
    figures = {}
    trial_offsets = {}
    cumulative_ns = 0
    for trial in sorted(trials, key=lambda item: item["trial"]):
        trial_offsets[trial["trial"]] = cumulative_ns
        cumulative_ns += trial["wall_time_ns"]
    for size in sizes:
        for scenario in SCENARIOS:
            pair = {implementation: groups[(implementation, scenario, size)] for implementation in IMPLEMENTATIONS}
            values = {implementation: [sample["elapsed_ns"] for row in pair[implementation]
                                       for sample in row["latency_samples"]]
                      for implementation in IMPLEMENTATIONS}
            all_values = values["map"] + values["unordered_map"]
            low, high = min(all_values), max(all_values)
            logarithmic = high / low > 30
            for chart in ("timeline", "percentiles", "histogram"):
                figure, axis = plt.subplots(figsize=(7.0, 3.8), layout="constrained")
                if logarithmic:
                    if chart == "timeline":
                        axis.set_yscale("log")
                    else:
                        axis.set_xscale("log")
                for implementation in IMPLEMENTATIONS:
                    series = values[implementation]
                    color, label = COLORS[implementation], LABELS[implementation]
                    if chart == "timeline":
                        points = [((trial_offsets[row["trial"]] + sample["started_ns"]) / 1e9,
                                   sample["elapsed_ns"])
                                  for row in pair[implementation] for sample in row["latency_samples"]]
                        # Thin the drawing only; all samples remain in statistics and ECDF/histogram.
                        step = max(1, math.ceil(len(points) / 2000))
                        points = points[::step]
                        axis.plot([point[0] for point in points], [point[1] for point in points],
                                  ".", color=color, label=label, markersize=2.5, alpha=0.65)
                    elif chart == "percentiles":
                        ordered = sorted(series)
                        axis.step(ordered, [(index + 1) / len(ordered) * 100 for index in range(len(ordered))],
                                  where="post", color=color, label=label)
                    else:
                        bottom, top = low, high
                        if math.isclose(bottom, top):
                            bottom, top = bottom * 0.9, top * 1.1 + 1
                        if logarithmic:
                            bins = [math.exp(math.log(bottom) + (math.log(top) - math.log(bottom)) * index / 16)
                                    for index in range(17)]
                            bins[0], bins[-1] = bottom, top
                        else:
                            bins = [bottom + (top - bottom) * index / 16 for index in range(17)]
                        axis.hist(series, bins=bins, color=color, alpha=0.5, label=label,
                                  edgecolor="white", linewidth=0.3)
                if chart == "timeline":
                    axis.set_xlabel("Накопленное время измерительных процессов, с (без Docker)")
                    axis.set_ylabel("Задержка sampled-операции с таймером, нс")
                    axis.set_title("Задержка во времени (до 2000 точек на вариант)")
                elif chart == "percentiles":
                    axis.set_xlabel("Задержка sampled-операции с таймером, нс")
                    axis.set_ylabel("Доля измеренных операций, %")
                    axis.set_ylim(0, 102)
                    axis.set_title("Эмпирическое распределение (ECDF)")
                else:
                    axis.set_xlabel("Задержка sampled-операции с таймером, нс")
                    axis.set_ylabel("Количество измеренных операций")
                    axis.set_title("Гистограмма: 16 общих интервалов")
                axis.legend(loc="best", frameon=False)
                if logarithmic:
                    axis.set_title(axis.get_title() + "\nЗадержка: логарифмическая шкала")
                slug = f"{scenario}-{size}-{chart}"
                stream = io.StringIO()
                figure.savefig(stream, format="svg", metadata={"Date": None})
                plt.close(figure)
                svg = stream.getvalue()
                # Each inline SVG needs its own IDs; Matplotlib reuses figure_1 etc.
                for identifier in set(re.findall(r'\bid="([^"]+)"', svg)):
                    unique = slug + "-" + identifier
                    svg = svg.replace('id="' + identifier + '"', 'id="' + unique + '"')
                    svg = svg.replace('href="#' + identifier + '"', 'href="#' + unique + '"')
                    svg = svg.replace('url(#' + identifier + ')', 'url(#' + unique + ')')
                (chart_dir / (slug + ".svg")).write_text(svg, encoding="utf-8")
                figures[slug] = svg[svg.index("<svg"):]
    return figures


def format_number(value):
    return f"{value:,.2f}".replace(",", " ")


def write_report(directory, manifest, trials, observations, complete, run_records):
    sizes = sizes_from_manifest(manifest)
    expected_cases = case_keys(sizes)
    case_count = len(expected_cases)
    groups = {key: sorted([row for row in observations if
                          (row["implementation"], row["scenario"], row["size"]) == key],
                         key=lambda row: row["trial"]) for key in expected_cases}
    summaries = {key: describe([row["mean_ns_per_op"] for row in rows]) for key, rows in groups.items()}
    sampled_summaries = {key: describe([sample["elapsed_ns"] for row in rows
                                       for sample in row["latency_samples"]]) for key, rows in groups.items()}
    comparisons = []
    for index, (size, scenario) in enumerate((size, scenario) for size in sizes for scenario in SCENARIOS):
        comparisons.append(dict(size=size, scenario=scenario, **paired_comparison(
            [row["mean_ns_per_op"] for row in groups[("map", scenario, size)]],
            [row["mean_ns_per_op"] for row in groups[("unordered_map", scenario, size)]], 2026 + index)))
    totals = {phase: {key: sum(row["phases"][phase][key] for row in observations)
                      for key in ("operations", "key_accesses", "read_accesses", "write_accesses", "elapsed_ns")}
              for phase in PHASES}
    overhead = {"min_ns_per_op": min(trial["overhead"]["min_ns_per_op"] for trial in trials),
                "trial_medians_ns_per_op": describe([trial["overhead"]["median_ns_per_op"] for trial in trials]),
                "timer_pair_ns_median": statistics.median(
                    trial["overhead"]["timer_pair_ns_median"] for trial in trials),
                "timer_pair_ns_mean": statistics.mean(
                    trial["overhead"].get("timer_pair_ns_mean", trial["overhead"]["timer_pair_ns_median"])
                    for trial in trials),
                "timer_min_positive_delta_ns": min(
                    (trial["overhead"].get("timer_min_positive_delta_ns", 0) for trial in trials
                     if trial["overhead"].get("timer_min_positive_delta_ns", 0) > 0), default=0),
                "empty_calibration_iterations": {
                    "warmup": sum(trial["overhead"].get("warmup_empty_iterations", 0) for trial in trials),
                    "measurement": sum(trial["overhead"].get("measurement_empty_iterations", 0) for trial in trials)},
                "subtracted_from_results": False}
    summary = {"schema_version": 1, "report_status": "complete" if complete else "partial_smoke",
               "run_id": manifest.get("run_id"), "independent_trials": len(trials),
               "expected_trials": manifest["trials"], "sizes": list(sizes), "cases_per_trial": case_count,
               "logical_operation_key_accesses": 8,
               "distribution_unit": "sparsely sampled individual logical operations, including their timer pair",
               "statistical_independence_unit": "one fresh container / benchmark process per trial",
               "timeline_basis": "cumulative in-process benchmark wall time; Docker build/start gaps excluded",
               "percentile_method": "linear interpolation at (n-1)*p",
               "cases": [dict(implementation=key[0], scenario=key[1], size=key[2],
                              trial_mean_latency_ns=statistics_,
                              sampled_operation_latency_ns=sampled_summaries[key])
                         for key, statistics_ in sorted(summaries.items())],
               "paired_comparisons": comparisons, "phase_totals": totals,
               "overhead": overhead, "wall_time_seconds": manifest.get("wall_time_seconds"),
               "benchmark_process_wall_seconds": sum(trial["wall_time_ns"] for trial in trials) / 1e9,
               "benchmark_process_cpu_seconds": sum(trial["cpu_time_ns"] for trial in trials) / 1e9,
               "setup_seconds": sum(row["setup_ns"] for row in observations) / 1e9,
               "destruction_seconds": sum(row["destruction_ns"] for row in observations) / 1e9,
               "correctness_checks": len(observations),
               "sampled_operation_range": {
                   "below_100_ns": sum(sample["elapsed_ns"] < 100 for row in observations
                                       for sample in row["latency_samples"]),
                   "above_50_ms": sum(sample["elapsed_ns"] > 50000000 for row in observations
                                      for sample in row["latency_samples"])},
               "all_correct": all(row["correct"] for row in observations)}
    figures = make_charts(directory, groups, trials, sizes)
    (directory / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    with (directory / "observations.csv").open("w", encoding="utf-8", newline="") as stream:
        fields = ["trial", "implementation", "scenario", "size", "order_index", "mean_ns_per_op",
                  "measurement_operations", "measurement_elapsed_ns", "setup_ns", "destruction_ns", "correct"]
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for row in sorted(observations, key=lambda row: (row["trial"], row["order_index"])):
            writer.writerow({**{field: row[field] for field in fields if field in row},
                             "measurement_operations": row["phases"]["measurement"]["operations"],
                             "measurement_elapsed_ns": row["phases"]["measurement"]["elapsed_ns"]})
    with (directory / "latency-samples.csv").open("w", encoding="utf-8", newline="") as stream:
        fields = ["trial", "implementation", "scenario", "size", "operation_index", "started_ns", "elapsed_ns"]
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for row in sorted(observations, key=lambda row: (row["trial"], row["order_index"])):
            for sample in row["latency_samples"]:
                writer.writerow({**{field: row[field] for field in fields if field in row}, **sample})
    esc = lambda value: html.escape(str(value), quote=True)
    heading = "Микробенчмарки индекса пациентов: map и unordered_map"
    status = (f"Полная серия: {len(trials)} независимых прогонов, {case_count} случаев в каждом"
              if complete else f"НЕПОЛНЫЙ SMOKE-ОТЧЁТ: {len(trials)} прогонов; для ЛР3 нужны минимум 100")
    content = ["<!doctype html><html lang='ru'><meta charset='utf-8'>",
               "<meta name='viewport' content='width=device-width,initial-scale=1'>",
               f"<title>ЛР3 — {heading}</title>",
               """<style>body{font:16px/1.55 system-ui,sans-serif;color:#17233a;background:#f5f7fb;margin:0}
               main{max-width:1200px;margin:auto;padding:30px}h1{font-size:1.9rem;line-height:1.25}
               h2{margin-top:2.5rem}h3{margin-bottom:.3rem}.notice,section{background:white;border:1px solid #dce3ef;
               border-radius:10px;padding:18px;margin:20px 0}.warning{background:#fff1d6;border-color:#d19c34}
               .table{overflow-x:auto}table{border-collapse:collapse;width:100%;font-size:.9rem}
               th,td{padding:9px;border-bottom:1px solid #e1e6ef;text-align:right;white-space:nowrap}
               th:first-child,td:first-child{text-align:left}thead{background:#eef2f9}
               .charts{display:grid;grid-template-columns:repeat(auto-fit,minmax(320px,1fr));gap:12px}
               svg{width:100%;height:auto}code{background:#eef2f9;padding:2px 5px;border-radius:4px}
               .meta{color:#4d5e77;font-size:.93rem}a{color:#3155b9}nav a{margin-right:16px}
               details{margin:20px 0}pre{overflow:auto;background:#eef2f9;padding:15px;font-size:.8rem}
               @media print{body{background:white}main{padding:0}.charts{display:block}section{break-inside:avoid}}
               </style><main>""",
               f"<h1>{heading}</h1><div class='notice{' warning' if not complete else ''}'><b>{status}</b></div>",
               f"<p class='meta'>Серия <code>{esc(manifest.get('run_id', ''))}</code> · "
               f"CPU <code>{esc(manifest.get('cpu', 'не указан'))}</code> · "
               f"seed {esc(manifest.get('seed'))}. Измерения однопоточные, без HTTP, PostgreSQL и Redis.</p>",
               "<p>Одна логическая операция — восемь обращений к существующим UUID-ключам. "
               "Чтение проверяет значения; запись обновляет существующие записи без роста индекса. "
               "Смешанный сценарий чередует четыре операции чтения и одну обновления в одном потоке; "
               "это не конкурентный доступ. Подготовка, проверка результата и освобождение памяти "
               "вынесены за границы измеряемых пакетов.</p>",
               "<p>Графики и основные перцентили описывают <b>выборочно измеренные отдельные "
               "логические операции</b>: одна из каждых 64 в измерительной фазе (128 на случай "
               "в одном прогоне). Они включают цену собственной пары чтений часов. "
               "Рядом приведены средние по пакетам для каждого из независимых прогонов; "
               "в них стоимость выборочного замера амортизируется. Отдельные операции одного "
               "процесса не считаются независимыми испытаниями. Перцентили вычислены линейной "
               "интерполяцией позиции (n−1)·p; выбросы не удаляются, overhead не вычитается.</p>",
               "<p>При отношении максимума к минимуму больше 30 задержки показаны "
               "в логарифмической шкале, а интервалы гистограммы геометрические. "
               "Все выбросы остаются на графике и в статистике.</p>",
               "<p>Временная ось складывает wall time предыдущих измерительных процессов "
               "и относительное время операции внутри текущего процесса. Она исключает "
               "промежутки сборки образов и запуска Docker; полная длительность серии "
               "приведена отдельно ниже.</p>",
               "<nav>" + " ".join(f"<a href='#{scenario}-{size}'>{esc(LABELS[scenario])}, {size}</a>"
                                   for size in sizes for scenario in SCENARIOS) + "</nav>"]
    content.append("<h2>Парное сравнение</h2><p>Для каждого прогона вычислено время map / время unordered_map. "
                   "Значение выше 1 означает преимущество unordered_map; ниже 1 — map. "
                   "Показана медиана парных отношений и 95% bootstrap-интервал медианы "
                   "(2000 перевыборок пар, фиксированный seed). Интервалы описывают эту машину "
                   "и эти данные; контейнеры используют общий хост и не устраняют внешнюю нагрузку.</p>")
    content.append("<div class='table'><table><thead><tr><th>Сценарий</th><th>Размер</th><th>Пар</th>"
                   "<th>map / unordered_map</th><th>95% CI</th></tr></thead><tbody>")
    for comparison in comparisons:
        low, high = comparison["bootstrap_95_ci"]
        content.append(f"<tr><td>{esc(LABELS[comparison['scenario']])}</td><td>{comparison['size']}</td>"
                       f"<td>{comparison['paired_trials']}</td><td>{comparison['median_ratio']:.3f}×</td>"
                       f"<td>[{low:.3f}; {high:.3f}]</td></tr>")
    content.append("</tbody></table></div>")
    for size in sizes:
        for scenario in SCENARIOS:
            content.append(f"<section id='{scenario}-{size}'><h2>{esc(LABELS[scenario])}: {size} записей</h2>"
                           "<h3>Выборка отдельных операций, включая пару чтений часов</h3>"
                           "<div class='table'><table><thead><tr><th>Контейнер</th><th>n</th><th>Mean</th>"
                           "<th>SD</th><th>Min</th><th>p50</th><th>p75</th><th>p90</th><th>p95</th>"
                           "<th>p99</th><th>Max</th></tr></thead><tbody>")
            for implementation in IMPLEMENTATIONS:
                stats = sampled_summaries[(implementation, scenario, size)]
                content.append(f"<tr><td>{esc(LABELS[implementation])}</td><td>{stats['count']}</td>" +
                               "".join(f"<td>{format_number(stats[field])}</td>" for field in
                                       ("mean", "standard_deviation", "min", "p50", "p75", "p90", "p95", "p99", "max"))
                               + "</tr>")
            content.append("</tbody></table></div><h3>Распределение средних независимых прогонов</h3>"
                           "<div class='table'><table><thead><tr><th>Контейнер</th><th>n</th><th>Mean</th>"
                           "<th>SD</th><th>Min</th><th>p50</th><th>p75</th><th>p90</th><th>p95</th>"
                           "<th>p99</th><th>Max</th></tr></thead><tbody>")
            for implementation in IMPLEMENTATIONS:
                stats = summaries[(implementation, scenario, size)]
                content.append(f"<tr><td>{esc(LABELS[implementation])}</td><td>{stats['count']}</td>" +
                               "".join(f"<td>{format_number(stats[field])}</td>" for field in
                                       ("mean", "standard_deviation", "min", "p50", "p75", "p90", "p95", "p99", "max"))
                               + "</tr>")
            content.append("</tbody></table></div><p class='meta'>Все задержки — наносекунды "
                           "на логическую операцию из 8 обращений. Графики используют все "
                           "выборочные операции, кроме прореживания точек только временного графика.</p><div class='charts'>")
            for chart in ("timeline", "percentiles", "histogram"):
                content.append("<div>" + figures[f"{scenario}-{size}-{chart}"] + "</div>")
            content.append("</div></section>")
    content.append("<h2>Фазы, длительности и счётчики</h2><div class='table'><table><thead><tr>"
                   "<th>Фаза</th><th>Логических операций</th><th>Обращений к ключам</th>"
                   "<th>Чтений</th><th>Обновлений</th><th>Сумма времени, с</th></tr></thead><tbody>")
    for phase in PHASES:
        counters = totals[phase]
        content.append(f"<tr><td>{esc(phase)}</td>" + "".join(f"<td>{counters[field]:,}</td>" for field in
                       ("operations", "key_accesses", "read_accesses", "write_accesses")) +
                       f"<td>{counters['elapsed_ns'] / 1e9:.6f}</td></tr>")
    content.append("</tbody></table></div>")
    wall_time = manifest.get("wall_time_seconds")
    wall_text = f"{wall_time:.3f} с" if isinstance(wall_time, (float, int)) else "не записана"
    content.append(f"<p>Полная длительность серии на хосте: <b>{wall_text}</b> "
                   "(включая запуск контейнеров и подготовку образов; границы зафиксированы manifest). "
                   f"Сумма wall time C++-процессов: {summary['benchmark_process_wall_seconds']:.3f} с; "
                   f"CPU time: {summary['benchmark_process_cpu_seconds']:.3f} с. "
                   f"Подготовка индексов: {summary['setup_seconds']:.3f} с; "
                   f"освобождение индексов: {summary['destruction_seconds']:.3f} с. "
                   f"Успешных проверок корректности: {summary['correctness_checks']}.</p>")
    content.append("<p>Ориентир задания — от 100 нс до 50 мс на операцию. Среди "
                   f"выборочно измеренных операций ниже 100 нс: {summary['sampled_operation_range']['below_100_ns']}; "
                   f"выше 50 мс: {summary['sampled_operation_range']['above_50_ms']}. "
                   "Реальные выбросы сохраняются; прерывания хоста могут влиять на максимумы.</p>")
    overhead_median = overhead["trial_medians_ns_per_op"]["p50"]
    content.append("<h2>Overhead инструмента</h2><p>Пустой измерительный каркас использует тот же "
                   "размер пакета и барьеры оптимизации, но не выполняет операции индекса. "
                   f"Минимальная оценка: <b>{overhead['min_ns_per_op']:.3f} нс/операцию</b>; "
                   f"медиана оценок по независимым прогонам: <b>{overhead_median:.3f} нс/операцию</b>. "
                   f"Медианная цена пары чтений часов: {overhead['timer_pair_ns_median']:.3f} нс; "
                   f"средняя оценка пары: {overhead['timer_pair_ns_mean']:.3f} нс; "
                   f"минимальная ненулевая наблюдаемая дельта: {overhead['timer_min_positive_delta_ns']:.3f} нс. "
                   "Нулевая медиана пары часов означает квантование таймера на этой машине, "
                   "а не бесплатное измерение. Цена часов амортизируется пакетом; пустой каркас "
                   "включает выборочные замеры с тем же шагом 64. " +
                   ("Медианная оценка не превышает ориентир 5 нс." if overhead_median <= 5
                    else "Ориентир 5 нс не достигнут; фактическая оценка приведена без корректировки результатов.")
                   + " Пустой каркас не оценивает все аппаратные эффекты и не является гарантией "
                   "точности отдельного обращения. Накладные расходы Docker/build находятся вне "
                   "времени операций, но включены в полную длительность серии. "
                   f"Отдельно выполнено пустых калибровочных итераций: "
                   f"{overhead['empty_calibration_iterations']['warmup']:,} в warmup и "
                   f"{overhead['empty_calibration_iterations']['measurement']:,} при измерении каркаса; "
                   "они не смешаны со счётчиками обращений к индексу.</p>")
    content.append("<p>Число независимых прогонов важнее количества внутренних итераций. "
                   "Все варианты в паре используют одинаковые ключи и расписание; порядок AB/BA "
                   "чередуется. Начальное состояние каждого случая создаётся заново. "
                   "Процесс закреплён за одним CPU, но фоновые задачи хоста, частота CPU и общий "
                   "кэш могут влиять на результаты. CI или другая машина дадут другие числа.</p>")
    content.append("<details><summary>Конфигурация и метаданные серии</summary><pre>" +
                   esc(json.dumps({key: value for key, value in manifest.items() if key != "runs"},
                                  ensure_ascii=False, indent=2)) + "</pre></details>"
                   "<p class='meta'>Источник: manifest.json и trial-*.json. Экспорт: summary.json, "
                   "observations.csv, latency-samples.csv и charts/*.svg. Графики построены Matplotlib; HTML содержит "
                   "SVG целиком и открывается без сети.</p></main></html>")
    (directory / "report.html").write_text("\n".join(content), encoding="utf-8")
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, type=Path, help="Directory containing manifest.json and trial-*.json")
    parser.add_argument("--allow-partial", action="store_true", help="Label incomplete runs as smoke, never as a final LR3 series")
    args = parser.parse_args(argv)
    try:
        values = load_trials(args.input.resolve(), args.allow_partial)
        summary = write_report(args.input.resolve(), *values)
    except (OSError, ValueError, KeyError, TypeError, ZeroDivisionError) as error:
        print("Report error: " + str(error), file=sys.stderr)
        return 1
    print(json.dumps({"report": str(args.input.resolve() / "report.html"),
                      "status": summary["report_status"],
                      "independent_trials": summary["independent_trials"]}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
