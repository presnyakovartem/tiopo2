"""JUnit results and Allure 2 reports for the disposable Lab 2 stand."""

from __future__ import annotations

import html
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import xml.etree.ElementTree as ET


@contextmanager
def history_lock(history: Path | None):
    if history is None:
        yield
        return
    import fcntl  # The test runner is a Linux container.
    history.mkdir(parents=True, exist_ok=True)
    with (history / ".lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            yield
        finally:
            fcntl.flock(lock, fcntl.LOCK_UN)


def discover_tests(binary: Path) -> list[tuple[str, str]]:
    """List real GoogleTest cases without executing fixture setup or test code."""
    result = subprocess.run(
        [str(binary), "--gtest_list_tests"], text=True,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30, check=True,
    )
    suite = ""
    cases = []
    for line in result.stdout.splitlines():
        name = line.split("#", 1)[0].strip()
        if not name:
            continue
        if not line[0].isspace() and name.endswith("."):
            suite = name[:-1]
        elif line[0].isspace() and suite:
            cases.append((suite, name))
    if not cases:
        raise RuntimeError(f"GoogleTest discovered no cases in {binary.name}")
    return cases


def write_cases(path: Path, stage: str, cases: list[tuple[str, str]],
                status: str, reason: str) -> None:
    """Represent blocked cases and infrastructure failures in standard JUnit XML."""
    root = ET.Element("testsuites", name=stage, tests=str(len(cases)),
                      failures=str(len(cases) if status == "failed" else 0),
                      disabled="0", errors="0", time="0")
    groups: dict[str, list[str]] = {}
    for suite, name in cases:
        groups.setdefault(suite, []).append(name)
    for suite, names in groups.items():
        node = ET.SubElement(root, "testsuite", name=f"{stage}.{suite}",
                             tests=str(len(names)), errors="0", time="0",
                             skipped=str(len(names) if status == "skipped" else 0),
                             failures=str(len(names) if status == "failed" else 0))
        for name in names:
            case = ET.SubElement(node, "testcase", name=name,
                                 classname=f"{stage}.{suite}", time="0")
            kind = "skipped" if status == "skipped" else "failure"
            ET.SubElement(case, kind, message=reason).text = reason
    path.parent.mkdir(parents=True, exist_ok=True)
    ET.indent(root)
    ET.ElementTree(root).write(path, encoding="utf-8", xml_declaration=True)


def qualify_result(path: Path, stage: str) -> None:
    """Keep repeated integration runs separately visible and stable in trends."""
    tree = ET.parse(path)
    for suite in tree.iter("testsuite"):
        name = suite.get("name", "GoogleTest")
        if not name.startswith(stage + "."):
            suite.set("name", f"{stage}.{name}")
        for case in suite.findall("testcase"):
            classname = case.get("classname", "GoogleTest")
            if not classname.startswith(stage + "."):
                case.set("classname", f"{stage}.{classname}")
    tree.write(path, encoding="utf-8", xml_declaration=True)


def result_counts(results: Path) -> dict[str, int]:
    counts = dict(passed=0, failed=0, skipped=0)
    for path in sorted(results.glob("*.xml")):
        for case in ET.parse(path).iter("testcase"):
            if case.find("skipped") is not None:
                counts["skipped"] += 1
            elif case.find("failure") is not None or case.find("error") is not None:
                counts["failed"] += 1
            else:
                counts["passed"] += 1
    return counts


def generate_reports(artifacts: Path, summary: dict, history: Path | None) -> None:
    """Always produce a small summary; Allure errors still fail the pipeline."""
    results = artifacts / "results"
    summary["counts"] = result_counts(results)
    (artifacts / "summary.json").write_text(
        json.dumps(summary, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    rows = "".join(
        f"<tr><td>{html.escape(name)}</td><td>{html.escape(str(value.get('status')))}</td>"
        f"<td>{html.escape(str(value.get('reason', '')))}</td></tr>"
        for name, value in summary.get("stages", {}).items()
    )
    (artifacts / "index.html").write_text(
        "<!doctype html><html lang='en'><meta charset='utf-8'>"
        "<title>DentoBase Lab 2</title><style>body{font:16px system-ui;max-width:1000px;"
        "margin:3rem auto;padding:0 1rem}table{border-collapse:collapse;width:100%}"
        "td,th{padding:.7rem;border:1px solid #ccc;text-align:left}</style>"
        f"<h1>DentoBase Lab 2</h1><p>Run: {html.escape(summary['run_id'])}</p>"
        f"<p>{html.escape(str(summary['counts']))}</p><table><tr><th>Stage</th>"
        f"<th>Status</th><th>Details</th></tr>{rows}</table><p>"
        "<a href='allure-single/index.html'>Standalone Allure report</a> · "
        "<a href='allure-report/index.html'>Allure with history</a> · "
        "<a href='cleanup.json'>Storage restoration evidence</a> · "
        "<a href='summary.json'>Run details</a></p></html>", encoding="utf-8")

    with history_lock(history):
        generate_allure(artifacts, summary, history)


def executor_metadata(summary: dict) -> dict:
    """Describe the CI job using public predefined variables only."""
    if os.environ.get("GITLAB_CI", "").lower() == "true":
        order = int(time.time())
        for candidate in (os.environ.get("CI_PIPELINE_IID"), os.environ.get("CI_PIPELINE_ID")):
            try:
                number = int(candidate or "")
            except ValueError:
                continue
            if number >= 0:
                order = number
                break
        pipeline = os.environ.get("CI_PIPELINE_ID")
        executor = {
            "name": "GitLab CI", "type": "gitlab", "buildOrder": order,
            "buildName": f"Pipeline {pipeline} ({summary['run_id']})" if pipeline else summary["run_id"],
        }
        if os.environ.get("CI_PIPELINE_URL"):
            executor["buildUrl"] = os.environ["CI_PIPELINE_URL"]
        return executor
    executor = {
        "name": "GitHub Actions" if os.environ.get("GITHUB_ACTIONS") else "Local Docker",
        "type": "github" if os.environ.get("GITHUB_ACTIONS") else "local",
        "buildName": summary["run_id"],
        "buildOrder": int(os.environ.get("GITHUB_RUN_NUMBER") or str(int(time.time()))),
    }
    if os.environ.get("GITHUB_SERVER_URL") and os.environ.get("GITHUB_REPOSITORY"):
        executor["buildUrl"] = (f"{os.environ['GITHUB_SERVER_URL']}/"
                                f"{os.environ['GITHUB_REPOSITORY']}/actions/runs/"
                                f"{os.environ.get('GITHUB_RUN_ID', '')}")
    return executor


def generate_allure(artifacts: Path, summary: dict, history: Path | None) -> None:
    results = artifacts / "results"
    # Allure JUnit plugin reads these XML files. Existing history is copied into
    # results before generation, then saved only after both reports succeed.
    if history and history.is_dir():
        shutil.copytree(history, results / "history", dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns(".lock"))
    executor = executor_metadata(summary)
    properties = (
        f"run_id={summary['run_id']}\nseed={summary['seed']}\n"
        "stand=HTTP application + PostgreSQL + Redis\n"
        "e2e=separate HTTP client container\nexecution=unit -> integration -> e2e\n"
        f"ci_provider={executor['name']}\n")
    if executor["type"] == "gitlab":
        for name in ("CI_PIPELINE_ID", "CI_PIPELINE_IID", "CI_PIPELINE_URL",
                     "CI_PROJECT_URL", "CI_JOB_ID", "CI_JOB_URL"):
            value = os.environ.get(name)
            if value:
                safe_value = value.replace("\r", "").replace("\n", " ")
                properties += f"{name.lower()}={safe_value}\n"
    (results / "environment.properties").write_text(properties, encoding="utf-8")
    # reportUrl is optional. Publish a known report URL before adding one;
    # CI_PIPELINE_URL describes the build, not a hosted HTML report.
    (results / "executor.json").write_text(json.dumps(executor), encoding="utf-8")
    env = dict(os.environ, ALLURE_NO_ANALYTICS="1")
    launcher = shutil.which("allure")
    if not launcher:
        raise RuntimeError("Allure 2 is not installed in the test runner")
    resolved = Path(launcher).resolve()
    native = resolved.parent.parent / "dist" / "bin" / "allure"
    if native.is_file() and os.access(native, os.X_OK):
        # npm also bundles the Java launcher; it does not require Node.js.
        launcher = str(native)
    for folder, options in (("allure-report", []), ("allure-single", ["--single-file"])):
        result = subprocess.run(
            [launcher, "generate", str(results), "--output", str(artifacts / folder),
             "--clean", *options], env=env, text=True,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180,
        )
        (artifacts / "logs" / f"{folder}.log").write_text(result.stdout, encoding="utf-8")
        print(result.stdout, end="", flush=True)
        if result.returncode:
            raise RuntimeError(f"Allure generation failed ({folder}); see logs/{folder}.log")
    generated_history = artifacts / "allure-report" / "history"
    if history and generated_history.is_dir():
        history.mkdir(parents=True, exist_ok=True)
        for path in generated_history.iterdir():
            if path.is_file():
                shutil.copy2(path, history / path.name)
