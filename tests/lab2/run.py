#!/usr/bin/env python3
"""Build and run the disposable Lab 2 Docker stand from Linux, WSL or Windows."""

import argparse
from datetime import datetime, timezone
import getpass
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import uuid


ROOT = Path(__file__).resolve().parents[2]


class StageFailed(RuntimeError):
    """The stage coordinator already recorded the test/infrastructure failure."""


def execute(command, env, log, timeout=None):
    print("+ " + " ".join(str(x) for x in command), flush=True)
    with log.open("w", encoding="utf-8") as stream:
        process = subprocess.Popen(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True,
                                   encoding="utf-8", errors="replace")
        try:
            if timeout is not None:
                output, _ = process.communicate(timeout=timeout)
                stream.write(output)
                print(output, end="", flush=True)
            else:
                for line in process.stdout:
                    stream.write(line)
                    stream.flush()
                    print(line, end="", flush=True)
                process.wait()
        except BaseException:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            raise
        return process.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-id", default=os.environ.get("DENTOBASE_RUN_ID"))
    parser.add_argument("--seed", type=int, default=int(os.environ.get("DENTOBASE_TEST_SEED", "2026")))
    parser.add_argument("--integration-repeat", type=int, default=2)
    parser.add_argument("--fail-stage", choices=("unit", "integration", "e2e"),
                        default=os.environ.get("DENTOBASE_FAIL_STAGE") or None)
    parser.add_argument("--history-dir", type=Path)
    parser.add_argument("--no-build", action="store_true", help="Reuse a previously built test image")
    parser.add_argument("--offline-unit", action="store_true", help="Unit suite with Docker --network none")
    args = parser.parse_args()
    if not 0 <= args.seed <= 99999 or args.integration_repeat < 2:
        parser.error("seed must be 0..99999; integration-repeat must be at least 2")
    run_id = args.run_id or (datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8])
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,47}", run_id):
        parser.error("run-id must contain 1..48 lowercase letters, digits or hyphens")
    if not shutil.which("docker"):
        parser.error("docker not found; run this command in Linux/WSL with Docker and Compose v2")
    artifacts = ROOT / "test-results" / "lab2" / run_id
    if artifacts.exists():
        parser.error("run-id already exists; choose a fresh ID to preserve reports")
    artifacts.mkdir(parents=True)
    for name in ("app", "client", "logs", "results", "traffic"):
        (artifacts / name).mkdir()
    user = re.sub(r"[^a-zA-Z0-9_-]", "_", getpass.getuser())
    history = (args.history_dir or ROOT / "test-results" / "lab2-history" / user).resolve()
    history.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DENTOBASE_RUN_ID=run_id,
               DENTOBASE_TEST_SEED=str(args.seed),
               DENTOBASE_INTEGRATION_REPEAT=str(args.integration_repeat),
               DENTOBASE_FAIL_STAGE=args.fail_stage or "",
               DENTOBASE_ARTIFACTS_HOST=artifacts.as_posix(),
               DENTOBASE_HISTORY_HOST=history.as_posix())
    image = "dentobase-lab2-tests:local" if args.no_build else "dentobase-lab2-tests:" + run_id
    client_image = "dentobase-lab2-e2e:local" if args.no_build else "dentobase-lab2-e2e:" + run_id
    env["DENTOBASE_TEST_IMAGE"] = image
    env["DENTOBASE_E2E_IMAGE"] = client_image
    project = "dentobase-lab2-" + run_id
    runner = project + "-runner"
    client_runner = project + "-http-client"
    compose = ["docker", "compose", "-f", str(ROOT / "compose.lab2.yml"), "-p", project]
    stand_started = False
    pipeline_requested = False
    client_started = False
    client_code = 1
    finish_error = None
    exit_code = 1
    host_result = {"run_id": run_id, "project": project, "offline_unit": args.offline_unit}

    def interrupted(signum, _frame):
        raise KeyboardInterrupt("Interrupted by signal " + str(signum))

    def tools_stage(arguments, log_name, timeout=None):
        return execute(compose + ["run", "--rm", "--no-deps", "--name", runner, "tests", *arguments],
                       env, artifacts / log_name, timeout=timeout)

    def stop_named_container(name):
        lookup_log = artifacts / (name.removeprefix(project) + "-inspect.log")
        if execute(["docker", "ps", "--all", "--quiet", "--filter", "name=^/" + name + "$"],
                   env, lookup_log, timeout=30):
            raise RuntimeError("Could not inspect the test container before cleanup")
        if lookup_log.read_text(encoding="utf-8").strip():
            if execute(["docker", "stop", "--time", "90", name], env,
                       artifacts / (name.removeprefix(project) + "-stop.log"), timeout=110):
                raise RuntimeError("Could not stop the test container before cleanup")

    signal.signal(signal.SIGTERM, interrupted)
    try:
        if execute(compose + ["version"], env, artifacts / "docker-version.log", timeout=30):
            raise RuntimeError("Docker Compose v2 is required")
        if execute(["docker", "info"], env, artifacts / "docker-info.log", timeout=30):
            raise RuntimeError("Docker engine is unavailable")
        if not args.no_build:
            if execute(compose + ["build", "tests", "e2e"], env, artifacts / "build.log"):
                raise RuntimeError("Test runner image build failed; see build.log")
        if execute(["docker", "image", "inspect", "--format", "{{.Id}}", image],
                   env, artifacts / "image-id.log", timeout=30):
            raise RuntimeError("Test image is unavailable; run without --no-build first")
        # Pin the current run to an immutable image ID even when another developer builds.
        image_id = (artifacts / "image-id.log").read_text(encoding="utf-8").strip()
        if not re.fullmatch(r"sha256:[0-9a-f]{64}", image_id):
            raise RuntimeError("Docker returned an invalid image ID")
        env["DENTOBASE_TEST_IMAGE"] = image_id
        host_result["image_id"] = image_id
        if not args.no_build:
            if execute(["docker", "tag", image_id, "dentobase-lab2-tests:local"],
                       env, artifacts / "image-tag.log", timeout=30):
                raise RuntimeError("Could not update the cached test image")
        if not args.offline_unit:
            if execute(["docker", "image", "inspect", "--format", "{{.Id}}", client_image],
                       env, artifacts / "client-image-id.log", timeout=30):
                raise RuntimeError("HTTP E2E client image is unavailable; run without --no-build first")
            client_id = (artifacts / "client-image-id.log").read_text(encoding="utf-8").strip()
            if not re.fullmatch(r"sha256:[0-9a-f]{64}", client_id):
                raise RuntimeError("Docker returned an invalid HTTP client image ID")
            env["DENTOBASE_E2E_IMAGE"] = client_id
            host_result["e2e_image_id"] = client_id
            if not args.no_build and execute(["docker", "tag", client_id, "dentobase-lab2-e2e:local"],
                                             env, artifacts / "client-image-tag.log", timeout=30):
                raise RuntimeError("Could not update the cached HTTP client image")
        if args.offline_unit:
            exit_code = execute([
                "docker", "run", "--rm", "--network", "none", "--init",
                "-v", artifacts.as_posix() + ":/artifacts",
                "-e", "DENTOBASE_TEST_SEED=" + str(args.seed),
                image_id, "--offline-unit",
            ], env, artifacts / "offline-unit.log")
        else:
            # Set before up so partially started services are also torn down.
            stand_started = True
            if execute(compose + ["up", "-d", "--wait", "--quiet-pull", "postgres", "redis"],
                       env, artifacts / "stand-start.log"):
                raise RuntimeError("Test stand startup failed; see stand.log")
            pipeline_requested = True
            if tools_stage(["--prepare"], "prepare.log"):
                raise StageFailed("Test stand preparation failed")
            for stage in ("unit", "integration"):
                if tools_stage(["--stage", stage], stage + "-container.log"):
                    raise StageFailed(stage + " stage failed")
            # Only the application container can reach both the stores and HTTP clients.
            if execute(compose + ["up", "-d", "--wait", "--no-deps", "app"],
                       env, artifacts / "app-start.log"):
                raise RuntimeError("HTTP application startup failed")
            client_started = True
            client_code = execute(compose + ["run", "--rm", "--no-deps", "--name", client_runner, "e2e"],
                                  env, artifacts / "logs" / "e2e.log")
            exit_code = client_code
    except StageFailed as exc:
        host_result["stopped_reason"] = str(exc)
        exit_code = 1
    except (RuntimeError, OSError, subprocess.TimeoutExpired, KeyboardInterrupt) as exc:
        print(str(exc), file=sys.stderr)
        host_result["error"] = str(exc)
        finish_error = str(exc)
        exit_code = 1
    finally:
        # Complete rollback even if the runner was killed before its finally block.
        # Ignore further signals only while performing the bounded cleanup.
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        signal.signal(signal.SIGINT, signal.SIG_IGN)
        if stand_started:
            for name in (client_runner, runner):
                try:
                    stop_named_container(name)
                except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
                    host_result["runner_stop_error"] = str(exc)
                    finish_error = str(exc)
                    exit_code = 1
            try:
                if execute(compose + ["stop", "--timeout", "30", "app"], env,
                           artifacts / "app-stop.log", timeout=45):
                    # Stop every HTTP request before terminating database sessions/restoring tables.
                    execute(compose + ["kill", "app"], env, artifacts / "app-kill.log", timeout=30)
                    raise RuntimeError("HTTP application did not stop gracefully")
            except (OSError, RuntimeError, subprocess.TimeoutExpired) as exc:
                host_result["runner_stop_error"] = str(exc)
                finish_error = str(exc)
                exit_code = 1
            if pipeline_requested:
                if client_started:
                    try:
                        record_code = tools_stage(["--record-e2e", str(client_code)], "record-e2e.log", timeout=180)
                        host_result["record_e2e_exit_code"] = record_code
                        if record_code:
                            exit_code = 1
                    except (OSError, subprocess.TimeoutExpired) as exc:
                        host_result["record_e2e_error"] = str(exc)
                        finish_error = "HTTP result recording interrupted: " + str(exc)
                        exit_code = 1
                        try:
                            stop_named_container(runner)
                        except (OSError, RuntimeError, subprocess.TimeoutExpired) as stop_exc:
                            host_result["runner_stop_error"] = str(stop_exc)
                try:
                    finish_args = ["--finish"] + (["--error", finish_error] if finish_error else [])
                    finish_code = tools_stage(finish_args, "finish.log", timeout=420)
                    host_result["finish_exit_code"] = finish_code
                    if finish_code:
                        exit_code = 1
                except (OSError, subprocess.TimeoutExpired) as exc:
                    host_result["finish_error"] = str(exc)
                    exit_code = 1
                    try:
                        stop_named_container(runner)
                    except (OSError, RuntimeError, subprocess.TimeoutExpired) as stop_exc:
                        host_result["runner_stop_error"] = str(stop_exc)
            try:
                cleanup_code = execute(compose + ["run", "--rm", "--no-deps", "tests", "--cleanup-only"],
                                       env, artifacts / "host-cleanup.log", timeout=120)
                host_result["cleanup_exit_code"] = cleanup_code
                if cleanup_code:
                    exit_code = 1
            except (OSError, subprocess.TimeoutExpired) as exc:
                host_result["cleanup_error"] = str(exc)
                exit_code = 1
            try:
                execute(compose + ["logs", "--no-color"], env, artifacts / "stand.log", timeout=30)
            except (OSError, subprocess.TimeoutExpired) as exc:
                host_result["logs_error"] = str(exc)
            try:
                down_code = execute(compose + ["down", "--volumes", "--remove-orphans", "--timeout", "90"],
                                    env, artifacts / "stand-down.log", timeout=120)
                host_result["teardown_exit_code"] = down_code
                if down_code:
                    exit_code = 1
            except (OSError, subprocess.TimeoutExpired) as exc:
                host_result["teardown_error"] = str(exc)
                exit_code = 1
        standalone = artifacts / "allure-single" / "index.html"
        if standalone.exists():
            shutil.copyfile(standalone, artifacts / "report.html")
        host_result["exit_code"] = exit_code
        (artifacts / "host-summary.json").write_text(json.dumps(host_result, ensure_ascii=False, indent=2), encoding="utf-8")
        print("Artifacts: " + str(artifacts), flush=True)
        if standalone.exists():
            print("Allure: " + str(artifacts / "report.html"), flush=True)
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
