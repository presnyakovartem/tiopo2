#!/usr/bin/env python3
"""Summarize HTTP load tests; all time-series visualizations are in Grafana."""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import csv
from datetime import datetime, timezone
import gzip
import html
import json
import math
from pathlib import Path
import re
import statistics
import sys


PERCENTILES = (0.50, 0.75, 0.90, 0.95, 0.99)


def stamp(value):
    if isinstance(value, (float, int)):
        return float(value)
    # k6 emits RFC3339 nanoseconds; Python 3.10 accepts up to microseconds.
    normalized = re.sub(r"\.(\d+)", lambda match: "." + (match.group(1) + "000000")[:6],
                        str(value).replace("Z", "+00:00"))
    return datetime.fromisoformat(normalized).timestamp()


def iso(value):
    return datetime.fromtimestamp(value, timezone.utc).isoformat()


def percentile(values, probability):
    ordered = sorted(values)
    position = (len(ordered) - 1) * probability
    first, last = math.floor(position), math.ceil(position)
    return ordered[first] + (ordered[last] - ordered[first]) * (position - first)


def describe(values):
    values = [float(value) for value in values if value is not None and math.isfinite(value)]
    if not values:
        return {"count": 0, "min": None, "max": None, "mean": None, "median": None,
                **{f"p{round(p * 100)}": None for p in PERCENTILES}}
    return {"count": len(values), "min": min(values), "max": max(values),
            "mean": statistics.mean(values), "median": statistics.median(values),
            **{f"p{round(p * 100)}": percentile(values, p) for p in PERCENTILES}}


def json_lines(path):
    if not path.exists():
        compressed = path.with_suffix(path.suffix + ".gz")
        if not compressed.exists():
            return
        path = compressed
    opener = gzip.open if path.suffix == ".gz" else open
    with opener(path, "rt", encoding="utf-8") as stream:
        for line_number, line in enumerate(stream, 1):
            if not line.strip():
                continue
            try:
                yield json.loads(line)
            except json.JSONDecodeError as error:
                raise ValueError(f"{path.name}:{line_number}: malformed JSON; retain the raw evidence") from error


def load_requests(directory):
    sources = {name: [] for name in ("lab4_round_trip_duration", "lab4_request_duration", "http_req_duration")}
    metrics = defaultdict(list)
    needed_metrics = {"lab4_load_start_time", "lab4_journeys", "lab4_journey_duration",
                      "lab4_journeys_started", "lab4_http_attempts", "vus", "vus_max"}
    attempt_counts = Counter()
    attempts_available = False
    primary_found = False
    for event in json_lines(directory / "k6.jsonl"):
        if event.get("type") != "Point":
            continue
        name, data = event.get("metric", ""), event.get("data", {})
        if name not in sources and name not in needed_metrics:
            continue
        if primary_found and name in {"lab4_request_duration", "http_req_duration"}:
            continue
        if name == "lab4_round_trip_duration" and not primary_found:
            primary_found = True
            sources["lab4_request_duration"].clear()
            sources["http_req_duration"].clear()
        timestamp = stamp(data["time"])
        tags, value = data.get("tags", {}), data.get("value")
        if name == "lab4_http_attempts":
            if (not isinstance(value, (float, int)) or not math.isfinite(value)
                    or value < 0 or not float(value).is_integer()):
                raise ValueError("Invalid attempted-request counter")
            attempts_available = True
            attempt_counts[tags.get("phase", "unknown")] += int(value)
            continue
        if name in sources:
            if not isinstance(value, (int, float)) or not math.isfinite(value) or value < 0:
                raise ValueError(f"Invalid request duration: {value!r}")
            expected_status = int(tags.get("expected_status", 200))
            status = int(tags.get("status", 0))
            kind = tags.get("error_kind", "normal")
            outcome = tags.get("outcome")
            if outcome is None:
                outcome = ("expected_rejection" if kind == "expected" and status == expected_status
                           else "success" if kind == "normal" and status == expected_status
                           else "unexpected_failure")
            if outcome not in {"success", "expected_rejection", "unexpected_failure"}:
                raise ValueError(f"Unknown request outcome: {outcome}")
            row = dict(timestamp=timestamp, duration_ms=float(value), phase=tags.get("phase", "unknown"),
                       operation=tags.get("operation", tags.get("name", "unknown")),
                       error_kind=kind, outcome=outcome, status=status,
                       expected_status=expected_status, scenario=tags.get("scenario", "unknown"))
            sources[name].append(row)
        elif name in needed_metrics:
            metrics[name].append(dict(timestamp=timestamp, value=value, tags=tags))
    source = next((name for name, rows in sources.items() if rows), "http_req_duration")
    requests = sources[source]
    requests.sort(key=lambda row: row["timestamp"])
    metrics["_attempts_by_phase"] = dict(attempt_counts)
    metrics["_attempt_counter_available"] = attempts_available
    return requests, metrics, source


def seconds(stage):
    if "duration_seconds" in stage:
        return float(stage["duration_seconds"])
    value = str(stage.get("duration", "0s"))
    if value.endswith("ms"):
        return float(value[:-2]) / 1000
    multipliers = {"s": 1, "m": 60, "h": 3600}
    return float(value[:-1]) * multipliers[value[-1]]


def phase_intervals(config, start):
    result, cursor = [], start
    for index, stage in enumerate(config.get("stages", [])):
        duration = seconds(stage)
        if duration <= 0:
            raise ValueError("Every stage must have positive duration")
        phase = str(stage.get("phase", f"stage-{index}"))
        role = stage.get("role")
        if not role:
            role = next((word for word in ("warmup", "transition", "overload", "recovery", "cooldown")
                         if word in phase.lower()), "hold")
        result.append(dict(phase=phase, role=role, start=cursor, end=cursor + duration,
                           duration_seconds=duration, target_vus=stage.get("target", 0)))
        cursor += duration
    return result


def summarize_requests(rows, attempted=None):
    counts = Counter(row["outcome"] for row in rows)
    bad_attempts = sum(row["error_kind"] == "expected" for row in rows)
    normal = [row for row in rows if row["error_kind"] == "normal"]
    completed = len(rows)
    attempted = completed if attempted is None else attempted
    return {"requests": completed, "completed_requests": completed,
            "attempted_requests": attempted,
            "interrupted_or_unrecorded_requests": max(0, attempted - completed),
            "attempt_counter_deficit": max(0, completed - attempted),
            "successes": counts["success"],
            "expected_rejections": counts["expected_rejection"],
            "unexpected_failures": counts["unexpected_failure"],
            "error_attempts": bad_attempts,
            "actual_erroneous_operation_percent": bad_attempts / len(rows) * 100 if rows else None,
            "unexpected_failure_rate": counts["unexpected_failure"] / len(rows) if rows else None,
            "status_counts": dict(sorted(Counter(str(row["status"]) for row in rows).items())),
            "latency_ms": describe([row["duration_ms"] for row in rows]),
            "normal_latency_ms": describe([row["duration_ms"] for row in normal]),
            "expected_rejection_latency_ms": describe([row["duration_ms"] for row in rows
                                                        if row["outcome"] == "expected_rejection"]),
            "unexpected_failure_latency_ms": describe([row["duration_ms"] for row in rows
                                                        if row["outcome"] == "unexpected_failure"])}


def buckets(rows, journeys, start, end, width=1):
    length = max(1, math.ceil((end - start) / width))
    result = [dict(timestamp=start + index * width, window_seconds=min(width, end - (start + index * width)),
                   requests=0, successes=0, expected_rejections=0, unexpected_failures=0,
                   journeys=0, durations=[]) for index in range(length)]
    for row in rows:
        index = int((row["timestamp"] - start) // width)
        if 0 <= index < length:
            bucket = result[index]
            bucket["requests"] += 1
            bucket[{"success": "successes", "expected_rejection": "expected_rejections",
                    "unexpected_failure": "unexpected_failures"}[row["outcome"]]] += 1
            if row["error_kind"] == "normal":
                bucket["durations"].append(row["duration_ms"])
    for journey in journeys:
        index = int((journey["timestamp"] - start) // width)
        if 0 <= index < length and journey["tags"].get("outcome", "success") == "success":
            result[index]["journeys"] += float(journey["value"])
    for bucket in result:
        elapsed = max(bucket["window_seconds"], 0.001)
        bucket["rps"] = bucket["requests"] / elapsed
        bucket["successful_rps"] = bucket["successes"] / elapsed
        bucket["unexpected_failure_rate"] = (bucket["unexpected_failures"] / bucket["requests"]
                                               if bucket["requests"] else None)
        bucket["journeys_per_second"] = bucket["journeys"] / elapsed
        bucket["normal_p95_ms"] = percentile(bucket["durations"], .95) if bucket["durations"] else None
        del bucket["durations"]
    return result


def is_stable(summary, slo):
    return bool(summary["requests"] and summary["normal_latency_ms"]["count"]
                and summary["unexpected_failure_rate"] <= slo["max_unexpected_failure_rate"]
                and summary["normal_latency_ms"]["p95"] <= slo["max_normal_p95_ms"])


def capacity_report(phases, scenario):
    if scenario != "ramp":
        return {"applicable": False}
    holds = [phase for phase in phases if phase["role"] in {"hold", "measure"} and phase["completed"]]
    stable = [phase for phase in holds if phase["slo_passed"]]
    unstable = [phase for phase in holds if not phase["slo_passed"]]
    return {"applicable": True, "completed_hold_phases": len(holds),
            "highest_stable_tested_vus": max((phase["target_vus"] for phase in stable), default=None),
            "first_unstable_tested_vus": unstable[0]["target_vus"] if unstable else None,
            "failure_boundary_observed": bool(unstable),
            "interpretation": ("First tested SLO violation observed; this is not an exact maximum capacity"
                               if unstable else "Failure boundary was not reached in completed hold stages")}


def recovery_report(phases, rows, journeys, slo, scenario, completed):
    if scenario != "stress":
        return {"applicable": False}
    overload = [phase for phase in phases if phase["role"] == "overload"]
    baseline = [phase for phase in phases if phase["role"] in {"hold", "normal"} and phase["completed"]]
    recovery = [phase for phase in phases if phase["role"] == "recovery"]
    observed = any(not phase["slo_passed"] for phase in overload if phase["requests"])
    result = dict(applicable=True, actual_overload_observed=observed, recovered=None,
                  recovery_seconds=None, window_seconds=5, required_consecutive_windows=3)
    if not completed or not overload or not recovery or not baseline or not observed:
        result["reason"] = ("Recovery requires a complete scenario, a baseline, a recovery stage, "
                            "and an observed SLO violation under overload")
        return result
    recovery_start, recovery_end = overload[-1]["end"], recovery[-1]["end"]
    baseline_rps = baseline[-1]["successful_rps"]
    result.update(overload_ended_at=iso(recovery_start), baseline_successful_rps=baseline_rps,
                  throughput_tolerance=0.20, recovered=False)
    streak = 0
    windows = buckets(rows, journeys, recovery_start, recovery_end, 5)
    for window in windows:
        good = (window["window_seconds"] >= 4.99 and window["requests"] > 0
                and window["normal_p95_ms"] is not None
                and window["normal_p95_ms"] <= slo["max_normal_p95_ms"]
                and window["unexpected_failure_rate"] <= slo["max_unexpected_failure_rate"]
                and window["successful_rps"] >= baseline_rps * .8)
        streak = streak + 1 if good else 0
        if streak == 3:
            result.update(recovered=True, recovery_seconds=window["timestamp"] + 5 - recovery_start,
                          stable_window_started_after_seconds=window["timestamp"] - 10 - recovery_start)
            break
    result["windows"] = windows
    return result


def slope_per_hour(points):
    if len(points) < 3:
        return None
    origin = points[0][0]
    xs, ys = [point[0] - origin for point in points], [point[1] for point in points]
    mean_x, mean_y = statistics.mean(xs), statistics.mean(ys)
    denominator = sum((value - mean_x) ** 2 for value in xs)
    return (sum((x - mean_x) * (y - mean_y) for x, y in zip(xs, ys)) / denominator * 3600
            if denominator else None)


def resource_report(path, start, end):
    grouped = defaultdict(list)
    for event in json_lines(path):
        timestamp = stamp(event.get("timestamp", event.get("time")))
        if start <= timestamp <= end:
            event["timestamp"] = timestamp
            grouped[event["component"]].append(event)
    output = {}
    for component, samples in sorted(grouped.items()):
        samples.sort(key=lambda item: item["timestamp"])
        metrics = {"cpu_percent": describe([sample.get("cpu_percent") for sample in samples]),
                   "ram_bytes": describe([sample.get("memory_bytes") for sample in samples])}
        names = {"block_read_bytes_total": "disk_read_bytes_per_second",
                 "block_write_bytes_total": "disk_write_bytes_per_second",
                 "network_receive_bytes_total": "network_receive_bytes_per_second",
                 "network_transmit_bytes_total": "network_transmit_bytes_per_second"}
        for counter, name in names.items():
            rates = []
            for first, second in zip(samples, samples[1:]):
                delta = second["timestamp"] - first["timestamp"]
                if (delta > 0 and first.get("container_id") == second.get("container_id")
                        and first.get(counter) is not None and second.get(counter) is not None
                        and second[counter] >= first[counter]):
                    rates.append((second[counter] - first[counter]) / delta)
            metrics[name] = describe(rates)
        points = [(sample["timestamp"], sample["memory_bytes"]) for sample in samples
                  if isinstance(sample.get("memory_bytes"), (int, float))]
        span = points[-1][0] - points[0][0] if len(points) > 1 else 0
        width = min(60, max(1, span * .1))
        metrics["memory_trend"] = dict(observed_seconds=span,
            slope_bytes_per_hour=slope_per_hour(points),
            first_window_median_bytes=statistics.median([value for timestamp, value in points
                if timestamp <= points[0][0] + width]) if points else None,
            last_window_median_bytes=statistics.median([value for timestamp, value in points
                if timestamp >= points[-1][0] - width]) if points else None,
            window_seconds=width, interpretation="Observed working-set trend; not a proof of presence/absence of a leak")
        metrics["samples"] = len(samples)
        output[component] = metrics
    return output


def write_csv(path, rows, fields):
    with path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)


def report(directory):
    manifest = json.loads((directory / "manifest.json").read_text(encoding="utf-8"))
    config_path = directory / "scenario.json"
    config = json.loads(config_path.read_text(encoding="utf-8")) if config_path.exists() else manifest.get("config", {})
    all_requests, metrics, metric_source = load_requests(directory)
    if not all_requests:
        raise ValueError("No HTTP request measurements were recorded")
    scenario = str(config.get("name", manifest.get("scenario", "unknown")))
    start_points = metrics.get("lab4_load_start_time", [])
    start = float(start_points[0]["value"]) if start_points else stamp(manifest.get("load_started_at", all_requests[0]["timestamp"]))
    intervals = phase_intervals(config, start)
    planned_end = intervals[-1]["end"] if intervals else all_requests[-1]["timestamp"]
    end = max(planned_end, max((row["timestamp"] for row in all_requests if row["phase"] != "setup"), default=start))
    exit_code = manifest.get("k6_exit_code", manifest.get("load_exit_code"))
    completed = manifest.get("load_completed", manifest.get("completed", exit_code in (0, 99))) is True
    if not completed:
        end = min(end, stamp(manifest.get("load_finished_at", all_requests[-1]["timestamp"])))
    requests = [row for row in all_requests if row["phase"] not in {"setup", "teardown"}]
    measured = [row for row in requests if "warmup" not in row["phase"].lower()]
    warmup = [row for row in requests if "warmup" in row["phase"].lower()]
    journeys = metrics.get("lab4_journeys", [])
    attempts_available = metrics["_attempt_counter_available"]
    attempts_by_phase = metrics["_attempts_by_phase"]

    def request_summary(rows, phase_names=None):
        if not attempts_available:
            return summarize_requests(rows)
        names = set(phase_names) if phase_names is not None else {row["phase"] for row in rows}
        return summarize_requests(rows, sum(value for phase, value in attempts_by_phase.items() if phase in names))

    slo_config = config.get("slo", {})
    slo = dict(max_normal_p95_ms=float(slo_config.get("max_normal_p95_ms", config.get("slo_p95_ms", 500))),
               max_unexpected_failure_rate=float(slo_config.get("max_unexpected_failure_rate", config.get("max_unexpected_error_rate", .01))))
    phases = []
    for interval in intervals:
        phase_rows = [row for row in requests if row["phase"] == interval["phase"]]
        phase = {**interval, **request_summary(phase_rows, [interval["phase"]])}
        phase["completed"] = completed or interval["end"] <= end + .5
        phase["rps"] = len(phase_rows) / interval["duration_seconds"]
        phase["successful_rps"] = phase["successes"] / interval["duration_seconds"]
        phase["successful_journeys"] = sum(float(row["value"]) for row in journeys
            if row["tags"].get("phase") == interval["phase"] and row["tags"].get("outcome", "success") == "success")
        phase["slo_passed"] = is_stable(phase, slo)
        phases.append(phase)
    throughput = buckets(requests, journeys, start, end)
    resources = resource_report(directory / "resources.jsonl", start, end)
    grouped_outcomes = Counter(row["outcome"] for row in measured)
    grafana_base = str(manifest.get("grafana_url", "http://localhost:3000")).split("/d/", 1)[0].rstrip("/")
    grafana = (grafana_base + "/d/dentobase-lab4/dentobase-lab4?from=" + str(int(start * 1000))
               + "&to=" + str(int(end * 1000)) + "&var-scenario=" + scenario)
    summary = dict(schema_version=1, run_id=manifest.get("run_id", directory.name),
        scenario=scenario, profile=config.get("profile", manifest.get("profile", "unknown")),
        load_completed=completed, report_status="complete" if completed else "partial",
        metric_source=metric_source, latency_unit="milliseconds; client wall round trip including connection and queueing",
        percentile_method="linear interpolation at (n-1)*p; raw request samples; no subtraction/trimming",
        started_at=iso(start), finished_at=iso(end), observed_duration_seconds=end - start,
        planned_duration_seconds=planned_end - start, configured_error_percent=config.get("error_percent", 0),
        attempt_counter_available=attempts_available,
        requests=request_summary(measured, [phase for phase in attempts_by_phase
            if phase not in {"setup", "teardown"} and "warmup" not in phase.lower()]),
        warmup=request_summary(warmup, [phase for phase in attempts_by_phase if "warmup" in phase.lower()]),
        setup=request_summary([row for row in all_requests if row["phase"] == "setup"], ["setup"]),
        teardown=request_summary([row for row in all_requests if row["phase"] == "teardown"], ["teardown"]),
        throughput=dict(unit="requests/second", bucket_seconds=1, includes_zero_windows=True,
            all_http_rps=describe([row["rps"] for row in throughput]),
            successful_http_rps=describe([row["successful_rps"] for row in throughput]),
            successful_journeys_per_second=describe([row["journeys_per_second"] for row in throughput])),
        slo=slo, phases=phases, capacity=capacity_report(phases, scenario),
        recovery=recovery_report(phases, requests, journeys, slo, scenario, completed),
        resources=resources, grafana_url=grafana,
        soak_interpretation=("Long-run working-set trends recorded; no universal memory-leak conclusion"
                             if scenario.startswith("soak") and completed and planned_end - start >= 600
                             else "Short/other run; does not establish long-term resource stability"),
        warnings=(["Primary full-round-trip source absent; available HTTP timing used as fallback"] if metric_source != "lab4_round_trip_duration" else []))
    if summary["capacity"].get("applicable"):
        summary["capacity"]["profile"] = summary["profile"]
        summary["capacity"]["short_diagnostic_only"] = summary["profile"] in {"smoke", "defense"}
        if summary["capacity"]["short_diagnostic_only"]:
            summary["capacity"]["interpretation"] += "; short demonstration stages do not establish long-term sustainable capacity"
    if summary["recovery"].get("applicable"):
        summary["recovery"]["short_diagnostic_only"] = summary["profile"] in {"smoke", "defense"}
    if grouped_outcomes["unexpected_failure"]:
        summary["warnings"].append("Unexpected application/transport failures observed; expected 4xx are reported separately")
    if not resources:
        summary["warnings"].append("No component resource samples in the load interval")
    if not attempts_available:
        summary["warnings"].append("Attempt counter unavailable; attempted_requests falls back to completed requests; interruptions cannot be quantified")
    if summary["requests"]["interrupted_or_unrecorded_requests"]:
        summary["warnings"].append("Some recorded attempts have no completed latency; report this censoring separately from unexpected failures")
    if summary["requests"]["attempt_counter_deficit"]:
        summary["warnings"].append("Completed latency records exceed recorded attempts; counter data is incomplete")
    for name, data in (("summary.json", summary), ("resource-summary.json", resources)):
        (directory / name).write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    write_csv(directory / "latencies.csv", all_requests, ["timestamp", "scenario", "phase", "operation",
        "error_kind", "outcome", "status", "expected_status", "duration_ms"])
    write_csv(directory / "throughput.csv", throughput, ["timestamp", "window_seconds", "requests", "successes",
        "expected_rejections", "unexpected_failures", "rps", "successful_rps", "journeys", "journeys_per_second", "normal_p95_ms"])
    write_html(directory, summary)
    return summary


def write_html(directory, summary):
    esc = lambda value: html.escape(str(value), quote=True)
    fmt = lambda value: "—" if value is None else f"{value:,.3f}" if isinstance(value, (int, float)) else esc(value)
    cells = lambda values: "".join("<td>" + fmt(value) + "</td>" for value in values)
    content = ["<!doctype html><html lang='ru'><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>",
        "<title>ЛР4 — Нагрузочное тестирование DentoBase</title><style>body{font:16px/1.55 system-ui,sans-serif;max-width:1250px;margin:auto;padding:28px;color:#17233a}table{border-collapse:collapse;width:100%;font-size:.9rem}td,th{padding:8px;border:1px solid #d8dfeb;text-align:right}td:first-child,th:first-child{text-align:left}thead{background:#eef2f9}.scroll{overflow:auto}.note{padding:16px;background:#eef2f9}pre{overflow:auto}a{color:#2855aa}</style>",
        "<h1>ЛР4: нагрузочное тестирование DentoBase</h1>",
        f"<p>Серия <b>{esc(summary['run_id'])}</b>, сценарий <b>{esc(summary['scenario'])}</b>, профиль {esc(summary['profile'])}. Статус: {esc(summary['report_status'])}.</p>",
        f"<p class='note'><a href='{esc(summary['grafana_url'])}'>Открыть все графики в Grafana за интервал этого прогона</a>. "
        "Grafana показывает задержки, перцентили, распределение, RPS, виртуальных пользователей и ресурсы компонентов. "
        "Этот HTML содержит численные результаты; графики строятся средствами Grafana.</p>",
        f"<p>Интервал {esc(summary['started_at'])} — {esc(summary['finished_at'])}; длительность {fmt(summary['observed_duration_seconds'])} с. "
        "Основные таблицы задержек исключают setup, warmup и teardown. Ожидаемые отказы ошибочных действий учитываются отдельно от сбоев системы. "
        "Перцентили вычислены по исходным запросам, выбросы сохранены.</p>",
        f"<p>Измеряемые действия: начатых HTTP-запросов <b>{summary['requests']['attempted_requests']}</b>, "
        f"с завершённой записью задержки <b>{summary['requests']['completed_requests']}</b>, "
        f"прерванных или незаписанных <b>{summary['requests']['interrupted_or_unrecorded_requests']}</b>. "
        "Для запросов без завершённого замера задержка не выдумывается. Доля неожиданных отказов "
        "рассчитывается по завершённым запросам; разрыв attempts/completed рассматривается отдельно. "
        + ("Счётчик попыток доступен." if summary['attempt_counter_available'] else
           "Счётчика попыток в этом старом прогоне нет; используется число завершённых запросов, разрыв оценить нельзя.") + "</p>"]
    request_sets = [("Все измеряемые запросы", summary["requests"]["latency_ms"]),
        ("Нормальные действия", summary["requests"]["normal_latency_ms"]),
        ("Ожидаемые отклонения", summary["requests"]["expected_rejection_latency_ms"]),
        ("Неожиданные сбои", summary["requests"]["unexpected_failure_latency_ms"])]
    content.append("<h2>Задержки HTTP, миллисекунды</h2><div class='scroll'><table><thead><tr><th>Группа</th><th>n</th><th>Min</th><th>Mean</th><th>p50</th><th>p75</th><th>p90</th><th>p95</th><th>p99</th><th>Max</th></tr></thead><tbody>")
    for label, stats in request_sets:
        content.append("<tr><td>" + esc(label) + "</td>" + cells([stats[key] for key in ("count", "min", "mean", "p50", "p75", "p90", "p95", "p99", "max")]) + "</tr>")
    content.append("</tbody></table></div><h2>Пропускная способность, секундные окна с нулевыми значениями</h2><table><thead><tr><th>Метрика</th><th>Min</th><th>Median</th><th>p75</th><th>p90</th><th>p95</th><th>p99</th><th>Max</th></tr></thead><tbody>")
    for name, stats in summary["throughput"].items():
        if isinstance(stats, dict):
            content.append("<tr><td>" + esc(name) + "</td>" + cells([stats[key] for key in ("min", "median", "p75", "p90", "p95", "p99", "max")]) + "</tr>")
    content.append("</tbody></table><h2>Фазы нагрузки</h2><div class='scroll'><table><thead><tr><th>Фаза</th><th>VU target</th><th>Начато</th><th>Завершено</th><th>Без завершённого замера</th><th>RPS</th><th>Ошибочных действий, %</th><th>Ожидаемых отказов</th><th>Неожиданных сбоев</th><th>p95 нормальных, ms</th><th>SLO</th></tr></thead><tbody>")
    for phase in summary["phases"]:
        content.append("<tr><td>" + esc(phase["phase"]) + "</td>" + cells([phase["target_vus"], phase["attempted_requests"],
            phase["completed_requests"], phase["interrupted_or_unrecorded_requests"], phase["rps"],
            phase["actual_erroneous_operation_percent"], phase["expected_rejections"], phase["unexpected_failures"],
            phase["normal_latency_ms"]["p95"], "passed" if phase["slo_passed"] else "not met"]) + "</tr>")
    content.append("</tbody></table></div><h2>Ресурсы компонентов</h2><p>CPU — проценты одного логического CPU; RAM — working set. "
        "Дисковые показатели — фактический cgroup block I/O. Tmpfs и page cache не обязаны давать физический I/O; нулевые значения сохранены.</p>"
        "<div class='scroll'><table><thead><tr><th>Компонент</th><th>CPU min / median / max, %</th><th>RAM min / median / max, MiB</th><th>Read min / median / max, B/s</th><th>Write min / median / max, B/s</th><th>RAM slope, MiB/hour</th></tr></thead><tbody>")
    triple = lambda stats, scale=1: " / ".join(fmt(stats[key] / scale if stats[key] is not None else None) for key in ("min", "median", "max"))
    for component, resource in summary["resources"].items():
        slope = resource["memory_trend"]["slope_bytes_per_hour"]
        content.append("<tr><td>" + esc(component) + "</td><td>" + triple(resource["cpu_percent"]) + "</td><td>"
            + triple(resource["ram_bytes"], 1048576) + "</td><td>" + triple(resource["disk_read_bytes_per_second"])
            + "</td><td>" + triple(resource["disk_write_bytes_per_second"]) + "</td><td>"
            + fmt(slope / 1048576 if slope is not None else None) + "</td></tr>")
    content.append("</tbody></table></div><h2>Предел нагрузки и восстановление</h2><pre>" + esc(json.dumps(
        {"capacity": summary["capacity"], "recovery": summary["recovery"], "slo": summary["slo"]}, ensure_ascii=False, indent=2)) + "</pre>"
        "<p>Устойчивая точка — только завершённая ступень, удовлетворяющая заданным p95 и доле неожиданных ошибок. "
        "Отсутствие отказа означает, что граница не достигнута в проверенном диапазоне. Восстановление подтверждается тремя последовательными "
        "пятисекундными окнами после реально наблюдавшегося перегруза.</p>")
    content.append("<p class='note'>" + esc(summary["soak_interpretation"]) + "</p><h2>Счётчики фаз и замечания</h2><pre>" + esc(json.dumps(
        {"warmup_requests": summary["warmup"]["requests"], "measurement_requests": summary["requests"]["requests"],
         "attempted_requests": summary["requests"]["attempted_requests"],
         "interrupted_or_unrecorded_requests": summary["requests"]["interrupted_or_unrecorded_requests"],
         "setup_requests": summary["setup"]["requests"], "teardown_requests": summary["teardown"]["requests"],
         "configured_error_percent": summary["configured_error_percent"],
         "actual_error_percent": summary["requests"]["actual_erroneous_operation_percent"],
         "warnings": summary["warnings"]}, ensure_ascii=False, indent=2)) + "</pre>"
        "<p>Источники: k6.jsonl, resources.jsonl, scenario.json, manifest.json. Экспорт: latencies.csv, throughput.csv, resource-summary.json, summary.json.</p></html>")
    (directory / "report.html").write_text("\n".join(content), encoding="utf-8")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        summary = report(args.input.resolve())
    except (ValueError, OSError, KeyError, TypeError, ZeroDivisionError) as error:
        print("Report generation failed: " + str(error), file=sys.stderr)
        return 1
    print(json.dumps({"report": str(args.input.resolve() / "report.html"), "status": summary["report_status"],
                      "requests": summary["requests"]["requests"], "grafana": summary["grafana_url"]}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
