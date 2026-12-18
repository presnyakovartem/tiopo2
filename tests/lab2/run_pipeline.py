#!/usr/bin/env python3
"""Run unit -> integration -> E2E against the isolated Lab 2 Docker stand."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import signal
import shutil
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET

from reporting import discover_tests, generate_reports, qualify_result, write_cases


class PipelineInterrupted(RuntimeError):
    pass


def write_json(path: Path, value: dict | list) -> None:
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    temporary.replace(path)


class Stand:
    """Snapshot and restore only the explicitly marked disposable test stand."""

    def __init__(self, artifacts: Path, run_id: str):
        self.artifacts = artifacts
        self.run_id = run_id
        self.pg_env = dict(os.environ)
       
        self.pg_args = (["--dbname", os.environ["DENTOBASE_DB_CONN"]]
                        if os.environ.get("DENTOBASE_DB_CONN") else [])
        self.redis = ["redis-cli", "--raw", "-h", os.environ.get("REDIS_HOST", "redis"),
                      "-p", os.environ.get("REDIS_PORT", "6379")]
        self.baseline = artifacts / "baseline.sql"
        self.fingerprint_before = ""
        self.privileges_before = ""
        self.snapshot_ready = False
        self.cleanups: list[dict] = []
        cleanup_path = artifacts / "cleanup.json"
        if cleanup_path.exists():
            self.cleanups = json.loads(cleanup_path.read_text(encoding="utf-8"))

    def sql(self, query: str) -> str:
        result = subprocess.run(
            ["psql", *self.pg_args, "-X", "-A", "-t", "--set", "ON_ERROR_STOP=1", "-c", query],
            env=self.pg_env, text=True, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, timeout=60, check=True,
        )
        return result.stdout.strip()

    def redis_command(self, *args: str) -> str:
        result = subprocess.run(self.redis + list(args), text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                timeout=30, check=True)
        output = result.stdout.strip()
        # redis-cli may return exit code zero for a Redis error reply.
        if output.startswith(("ERR ", "NOAUTH ", "WRONGPASS ")):
            raise RuntimeError(f"Redis command failed: {args[0]}")
        return output

    def guard(self) -> None:
        if not self.run_id:
            raise RuntimeError("DENTOBASE_RUN_ID must identify the disposable stand")
        if self.sql("SELECT current_database()") != "dentobase_lab2":
            raise RuntimeError("Refusing to modify a database other than dentobase_lab2")
        marker = self.sql("SELECT run_id FROM public.lab2_safety_marker")
        if marker != self.run_id:
            raise RuntimeError("PostgreSQL disposable stand marker does not match this run")
        if self.redis_command("GET", "lab2:safety:run_id") != self.run_id:
            raise RuntimeError("Redis disposable stand marker does not match this run")

    def fingerprint(self) -> str:
        tables = self.sql(
            "SELECT quote_ident(tablename) FROM pg_tables "
            "WHERE schemaname='public' ORDER BY tablename").splitlines()
        digest = hashlib.sha256()
        for table in tables:
            digest.update((table + "\n").encode())
            rows = self.sql(f"SELECT row_to_json(t)::text FROM public.{table} t "
                            "ORDER BY row_to_json(t)::text")
            digest.update((rows + "\n").encode())
        return digest.hexdigest()

    def privilege_fingerprint(self) -> str:
        # OIDs change during restore. Object names, owners and sorted ACL entries
        # identify the same policy without depending on internal object numbers.
        policy = self.sql("""
            SELECT row_to_json(policy)::text FROM (
                SELECT 'relation' AS kind, n.nspname AS schema_name,
                       c.relname AS object_name, pg_get_userbyid(c.relowner) AS owner_name,
                       CASE WHEN c.relacl IS NULL THEN NULL ELSE ARRAY(
                           SELECT acl::text FROM unnest(c.relacl) acl ORDER BY acl::text
                       ) END AS privileges
                FROM pg_class c JOIN pg_namespace n ON n.oid=c.relnamespace
                WHERE n.nspname='public'
                UNION ALL
                SELECT 'function', n.nspname,
                       p.proname || '(' || pg_get_function_identity_arguments(p.oid) || ')',
                       pg_get_userbyid(p.proowner),
                       CASE WHEN p.proacl IS NULL THEN NULL ELSE ARRAY(
                           SELECT acl::text FROM unnest(p.proacl) acl ORDER BY acl::text
                       ) END
                FROM pg_proc p JOIN pg_namespace n ON n.oid=p.pronamespace
                WHERE n.nspname='public'
                UNION ALL
                SELECT 'schema', '', nspname, pg_get_userbyid(nspowner),
                       CASE WHEN nspacl IS NULL THEN NULL ELSE ARRAY(
                           SELECT acl::text FROM unnest(nspacl) acl ORDER BY acl::text
                       ) END
                FROM pg_namespace WHERE nspname='public'
                UNION ALL
                SELECT 'database', '', datname, pg_get_userbyid(datdba),
                       CASE WHEN datacl IS NULL THEN NULL ELSE ARRAY(
                           SELECT acl::text FROM unnest(datacl) acl ORDER BY acl::text
                       ) END
                FROM pg_database WHERE datname=current_database()
            ) policy ORDER BY row_to_json(policy)::text
        """)
        return hashlib.sha256(policy.encode()).hexdigest()

    def snapshot(self) -> None:
        self.guard()
        if self.redis_command("DBSIZE") != "1":
            raise RuntimeError("Initial Redis database must contain only its safety marker")
        self.fingerprint_before = self.fingerprint()
        self.privileges_before = self.privilege_fingerprint()
        with self.baseline.open("wb") as output:
            subprocess.run(
                ["pg_dump", *self.pg_args, "--clean", "--if-exists"],
                env=self.pg_env, stdout=output, stderr=subprocess.PIPE,
                timeout=120, check=True,
            )
        manifest = {"run_id": self.run_id, "fingerprint": self.fingerprint_before,
                    "privileges_fingerprint": self.privileges_before,
                    "dump_sha256": hashlib.sha256(self.baseline.read_bytes()).hexdigest()}
        write_json(self.artifacts / "baseline.json", manifest)
        self.snapshot_ready = True

    def load_snapshot(self) -> bool:
        manifest_path = self.artifacts / "baseline.json"
        if not self.baseline.exists() or not manifest_path.exists():
            return False
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        if manifest["run_id"] != self.run_id:
            raise RuntimeError("Snapshot belongs to another disposable stand")
        digest = hashlib.sha256(self.baseline.read_bytes()).hexdigest()
        if digest != manifest["dump_sha256"]:
            raise RuntimeError("Snapshot is incomplete or has changed")
        self.fingerprint_before = manifest["fingerprint"]
        self.privileges_before = manifest["privileges_fingerprint"]
        self.snapshot_ready = True
        return True

    def restore(self, reason: str) -> None:
        record = {"reason": reason, "started_at": time.time(), "status": "failed"}
        try:
            if not self.snapshot_ready:
                raise RuntimeError("A completed snapshot is required before restoring storage")
            self.guard()
            self.sql("SELECT pg_terminate_backend(pid) FROM pg_stat_activity "
                     "WHERE datname=current_database() AND pid<>pg_backend_pid()")
            observed = self.fingerprint()
            record.update(fingerprint_observed_before_restore=observed,
                          data_differed_before_restore=observed != self.fingerprint_before,
                          redis_keys_before_restore=int(self.redis_command("DBSIZE")))
            with (self.artifacts / "logs" / "restore.log").open("ab") as log:
                subprocess.run(
                    ["psql", *self.pg_args, "-X", "--single-transaction", "--set", "ON_ERROR_STOP=1",
                     "--file", str(self.baseline)], env=self.pg_env,
                    stdout=log, stderr=subprocess.STDOUT, timeout=120, check=True,
                )
            if self.redis_command("FLUSHALL") != "OK":
                raise RuntimeError("Redis FLUSHALL did not succeed")
            self.redis_command("SET", "lab2:safety:run_id", self.run_id)
            self.guard()
            after = self.fingerprint()
            privileges_after = self.privilege_fingerprint()
            sessions = int(self.sql(
                "SELECT count(*) FROM pg_stat_activity WHERE datname=current_database() "
                "AND pid<>pg_backend_pid()"))
            keys = int(self.redis_command("DBSIZE"))
            record.update(fingerprint_before=self.fingerprint_before,
                          fingerprint_after=after, active_sessions=sessions, redis_keys=keys)
            record.update(privileges_fingerprint_before=self.privileges_before,
                          privileges_fingerprint_after=privileges_after)
            if (after != self.fingerprint_before or privileges_after != self.privileges_before
                    or sessions != 0 or keys != 1):
                raise RuntimeError("Restored stand differs from its initial snapshot")
            record["status"] = "passed"
        except Exception as exc:
            record["error"] = safe_error(exc)
            raise
        finally:
            record["finished_at"] = time.time()
            self.cleanups.append(record)
            write_json(self.artifacts / "cleanup.json", self.cleanups)

    def demonstrate_dirty_state(self, stage: str) -> dict:
        """Make rollback observable when a pipeline failure is explicitly requested."""
        if stage not in ("integration", "e2e"):
            raise ValueError("Only integration/E2E failure demos may modify the stand")
        self.guard()
        note = f"Intentional {stage} pipeline failure demonstration"
        # stage is selected from the two constants above, never user SQL input.
        self.sql(f"UPDATE public.lab2_baseline_notes SET note='{note}' WHERE id=1")
        if self.sql("SELECT note FROM public.lab2_baseline_notes WHERE id=1") != note:
            raise RuntimeError("Failure demonstration could not modify the baseline note")
        key = "lab2:failure_demo:dirty"
        if self.redis_command("SET", key, stage) != "OK":
            raise RuntimeError("Failure demonstration could not modify the Redis cache")
        dirty = self.fingerprint()
        if dirty == self.fingerprint_before:
            raise RuntimeError("Failure demonstration did not change the database fingerprint")
        return {"kind": "intentional infrastructure failure", "stage": stage,
                "changed_table": "lab2_baseline_notes", "changed_row_id": 1,
                "redis_key": key, "fingerprint_before": self.fingerprint_before,
                "fingerprint_after_mutation": dirty}


def safe_error(exc: BaseException) -> str:
    # CalledProcessError includes command arguments; redact connection strings
    # and credentials before adding an exception to a report or console output.
    text = str(exc)
    for name in ("DENTOBASE_DB_CONN", "PGPASSWORD"):
        value = os.environ.get(name)
        if value:
            text = text.replace(value, "[redacted]")
    return text


def run_command(command: list[str], logfile: Path, processes: list[dict],
                env: dict[str, str] | None = None) -> int:
    timeout = int(os.environ.get("DENTOBASE_STAGE_TIMEOUT", "600"))
    with logfile.open("w", encoding="utf-8") as log:
        proc = subprocess.Popen(command, env=env, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, start_new_session=True,
                                errors="replace")
        record = {"command": command, "pid": proc.pid, "started_at": time.time()}
        processes.append(record)

        def stream() -> None:
            assert proc.stdout is not None
            for line in proc.stdout:
                print(line, end="", flush=True)
                log.write(line)
                log.flush()

        thread = threading.Thread(target=stream, daemon=True)
        thread.start()
        try:
            return proc.wait(timeout=timeout)
        except BaseException:
            if proc.poll() is None:
                os.killpg(proc.pid, signal.SIGTERM)
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait(timeout=10)
            raise
        finally:
            thread.join(timeout=10)
            record.update(returncode=proc.returncode, finished_at=time.time())


class TestResultFailure(RuntimeError):
    """A real test failed; its existing XML already describes the failure."""


class Coordinator:
    """Persist sequential stages while Docker controls application/client lifetime."""

    def __init__(self, artifacts: Path, run_id: str):
        self.artifacts = artifacts
        self.results = artifacts / "results"
        self.logs = artifacts / "logs"
        self.results.mkdir(parents=True, exist_ok=True)
        self.logs.mkdir(parents=True, exist_ok=True)
        self.path = artifacts / "coordinator.json"
        self.run_id = run_id
        build = Path(os.environ.get("DENTOBASE_BUILD_DIR", "build-lab2")).resolve() / "dist"
        self.binaries = {"unit": build / "dentobase_tests",
                         "integration": build / "dentobase_integration_tests",
                         "e2e": build / "dentobase_e2e_tests"}
        if self.path.exists():
            self.state = json.loads(self.path.read_text(encoding="utf-8"))
            if self.state["summary"]["run_id"] != run_id:
                raise RuntimeError("Coordinator state belongs to another run")
        else:
            seed = int(os.environ.get("DENTOBASE_TEST_SEED", "2026"))
            repeats = int(os.environ.get("DENTOBASE_INTEGRATION_REPEAT", "2"))
            if not 0 <= seed <= 99999 or repeats < 2:
                raise RuntimeError("Seed must be 0..99999 and integration repeat must be at least 2")
            self.state = {"prepared": False, "finished": False, "discovered": {},
                          "summary": {"run_id": run_id, "seed": seed,
                                      "started_at": time.time(), "status": "running",
                                      "stages": {}, "processes": [], "integration_repeats": repeats,
                                      "e2e_boundary": "separate HTTP client container",
                                      "e2e_transport": "HTTP", "black_box": True}}
        self.summary = self.state["summary"]

    def save(self) -> None:
        write_json(self.path, self.state)

    def infrastructure_failure(self, stage: str, name: str, reason: str) -> None:
        write_cases(self.results / f"{stage}.pipeline.xml", stage,
                    [("Pipeline", name)], "failed", reason)

    def stand(self) -> Stand:
        stand = Stand(self.artifacts, self.run_id)
        if not stand.load_snapshot():
            raise RuntimeError("A completed baseline snapshot is required")
        return stand

    def prepare(self) -> int:
        if self.path.exists() or list(self.results.glob("*.xml")):
            raise RuntimeError("Choose a fresh artifact directory; this run already has state/results")
        self.save()
        try:
            for stage, binary in self.binaries.items():
                self.state["discovered"][stage] = discover_tests(binary)
            Stand(self.artifacts, self.run_id).snapshot()
            self.state["prepared"] = True
            self.summary["setup"] = {"status": "passed"}
            print("Prepared snapshot and test discovery; application must remain stopped", flush=True)
            return 0
        except BaseException as exc:
            reason = safe_error(exc)
            self.summary.update(error=reason, setup={"status": "failed", "reason": reason})
            self.infrastructure_failure("setup", "StandReady", reason)
            print(f"Preparation failed: {reason}", file=sys.stderr, flush=True)
            return 1
        finally:
            self.save()

    def require_stage(self, stage: str) -> None:
        if not self.state["prepared"] or self.state["finished"]:
            raise RuntimeError("Run --prepare first; a finished run cannot be reused")
        stages = self.summary["stages"]
        if stage in stages:
            raise RuntimeError(f"Stage {stage} already started; do not reuse its result files")
        for earlier in ("unit", "integration", "e2e"):
            if earlier == stage:
                break
            if stages.get(earlier, {}).get("status") != "passed":
                raise RuntimeError(f"Stage {stage} is blocked by {earlier}")

    def consume_result(self, label: str, code: int) -> None:
        output = self.results / f"{label}.xml"
        if not output.is_file():
            raise RuntimeError(f"{label} did not write GoogleTest XML (exit {code})")
        try:
            tree = ET.parse(output)
            cases = list(tree.iter("testcase"))
            qualify_result(output, label)
        except ET.ParseError:
            output.rename(output.with_suffix(".invalid-xml.txt"))
            raise RuntimeError(f"{label} produced incomplete GoogleTest XML")
        if not cases:
            raise RuntimeError(f"{label} XML contains no test cases")
        if any(c.find("failure") is not None or c.find("error") is not None for c in cases):
            raise TestResultFailure(f"{label} has failed assertions (exit {code}); see its XML/log")
        if code:
            raise RuntimeError(f"{label} tests/HTTP replay command exited with code {code}")
        if all(c.find("skipped") is not None for c in cases):
            raise RuntimeError(f"{label} executed no tests; all cases were skipped")

    def inject(self, stage: str, state: dict, stand: Stand | None) -> None:
        if os.environ.get("DENTOBASE_FAIL_STAGE") != stage:
            return
        state["test_execution_status"] = "passed"
        state["failure_injection"] = (stand.demonstrate_dirty_state(stage) if stand else
                                      {"kind": "intentional infrastructure failure",
                                       "stage": stage, "storage_modified": False})
        raise RuntimeError("Intentional infrastructure failure demonstration "
                           f"(DENTOBASE_FAIL_STAGE={stage}), injected after test execution")

    def fail(self, stage: str, state: dict, exc: BaseException) -> None:
        reason = safe_error(exc)
        state.update(status="failed", reason=reason)
        self.summary["error"] = reason
        if not isinstance(exc, TestResultFailure):
            name = ("InfrastructureFailureDemonstration" if state.get("failure_injection")
                    else "StageCompleted")
            self.infrastructure_failure(stage, name, reason)
        print(f"Stage {stage} failed: {reason}", file=sys.stderr, flush=True)

    def run_stage(self, stage: str) -> int:
        self.require_stage(stage)
        state = {"status": "running", "started_at": time.time()}
        self.summary["stages"][stage] = state
        self.save()  # An interrupted container is visible to --finish.
        code = 1
        try:
            stand = self.stand() if stage == "integration" else None
            env = dict(os.environ, DENTOBASE_INTEGRATION="1",
                       DENTOBASE_REDIS_HOST=os.environ.get("REDIS_HOST", "redis"),
                       DENTOBASE_REDIS_PORT=os.environ.get("REDIS_PORT", "6379"))
            repeats = self.summary["integration_repeats"] if stage == "integration" else 1
            for iteration in range(1, repeats + 1):
                label = f"integration.repeat{iteration}" if stage == "integration" else stage
                seed = (self.summary["seed"] + iteration - 1) % 100000
                command = [str(self.binaries[stage]), "--gtest_shuffle",
                           f"--gtest_random_seed={seed}",
                           f"--gtest_output=xml:{self.results / (label + '.xml')}"]
                print(f"Starting {label}, seed={seed}", flush=True)
                try:
                    result = run_command(command, self.logs / f"{label}.log",
                                         self.summary["processes"], env)
                    self.consume_result(label, result)
                finally:
                    if stand:
                        ignore_termination()
                        stand.restore(label)
                        install_signal_handlers()
                    self.save()
            state["test_execution_status"] = "passed"
            self.inject(stage, state, stand)
            state["status"] = "passed"
            code = 0
        except BaseException as exc:
            self.fail(stage, state, exc)
        finally:
            ignore_termination()
            state["finished_at"] = time.time()
            self.save()
        return code

    def import_client_artifacts(self) -> None:
        source = self.artifacts / "client" / "results" / "e2e.xml"
        if source.is_file():
            shutil.copy2(source, self.results / "e2e.xml")
        traffic = self.artifacts / "client" / "traffic"
        if traffic.is_dir():
            shutil.copytree(traffic, self.artifacts / "traffic", dirs_exist_ok=True)

    def record_e2e(self, exit_code: int) -> int:
        self.require_stage("e2e")
        state = {"status": "running", "started_at": self.summary["stages"]["integration"]["finished_at"],
                 "execution": "separate HTTP client container", "client_exit_code": exit_code}
        self.summary["stages"]["e2e"] = state
        self.summary["processes"].append({"command": ["dentobase_e2e_tests", "HTTP client"],
                                          "external_container": True, "returncode": exit_code,
                                          "log": "logs/e2e.log"})
        self.save()
        code = 1
        try:
            stand = self.stand()
            try:
                self.import_client_artifacts()
                self.consume_result("e2e", exit_code)
            finally:
                ignore_termination()
                stand.restore("e2e")  # Host must stop the application first.
                install_signal_handlers()
            state["test_execution_status"] = "passed"
            self.inject("e2e", state, stand)
            state["status"] = "passed"
            code = 0
        except BaseException as exc:
            self.fail("e2e", state, exc)
        finally:
            ignore_termination()
            state["finished_at"] = time.time()
            self.save()
        return code

    def missing_results(self, reason: str) -> None:
        for stage in ("unit", "integration", "e2e"):
            state = self.summary["stages"].get(stage)
            if state is None:
                self.summary["stages"][stage] = {"status": "skipped", "reason": reason}
            elif state["status"] == "running":
                state.update(status="failed", reason="Stage container was interrupted", finished_at=time.time())
                self.infrastructure_failure(stage, "StageInterrupted", state["reason"])
            labels = ([f"integration.repeat{i}" for i in range(1, self.summary["integration_repeats"] + 1)]
                      if stage == "integration" else [stage])
            for label in labels:
                path = self.results / f"{label}.xml"
                if path.exists():
                    try:
                        qualify_result(path, label)
                        continue
                    except ET.ParseError:
                        path.rename(path.with_suffix(".invalid-xml.txt"))
                if state and state.get("status") == "passed":
                    state.update(status="failed", reason=f"Completed stage is missing valid {label}.xml")
                    self.infrastructure_failure(stage, "MissingResult", state["reason"])
                write_cases(path, label, self.state["discovered"].get(stage, [("Pipeline", "NotStarted")]),
                            "skipped", reason)

    def coverage(self) -> None:
        build = Path(os.environ.get("DENTOBASE_BUILD_DIR", "build-lab2")).resolve()
        if not any(build.rglob("*.gcda")):
            self.summary["coverage"] = {"status": "skipped", "reason": "No execution counters available"}
            return
        folder = self.artifacts / "coverage"
        folder.mkdir(parents=True, exist_ok=True)
        try:
            result = run_command(
                ["gcovr", "--root", str(Path.cwd()), "--filter", "src/", "--exclude", "src/gui/",
                 "--html-details", str(folder / "index.html"), "--xml", str(folder / "cobertura.xml"),
                 "--json-summary", str(folder / "summary.json"), "--print-summary", str(build)],
                self.logs / "coverage.log", self.summary["processes"])
            if result:
                raise RuntimeError(f"gcovr exited with code {result}")
            self.summary["coverage"] = {"status": "passed", "path": "coverage/index.html"}
        except Exception as exc:
            reason = safe_error(exc)
            self.summary["coverage"] = {"status": "failed", "reason": reason}
            self.infrastructure_failure("coverage", "CoverageGenerated", reason)

    def finish(self, host_error: str | None) -> int:
        ignore_termination()  # Host bounds this container; finish rollback/report once started.
        if self.state["finished"]:
            return 0 if self.summary.get("status") == "passed" else 1
        if not self.state["prepared"]:
            for stage, binary in self.binaries.items():
                if stage not in self.state["discovered"]:
                    try:
                        self.state["discovered"][stage] = discover_tests(binary)
                    except Exception:
                        pass  # Setup failure remains visible even if discovery is unavailable.
            reason = self.summary.get("error") or host_error or "Pipeline preparation did not complete"
            self.infrastructure_failure("setup", "StandReady", reason)
            self.summary["error"] = reason
        elif host_error:
            self.summary["host_error"] = host_error
            self.infrastructure_failure("host", "HostOrchestration", host_error)
        if self.state["prepared"] and "e2e" not in self.summary["stages"]:
            self.import_client_artifacts()  # Retain completed assertions even if host was interrupted.
            if all(self.summary["stages"].get(s, {}).get("status") == "passed" for s in ("unit", "integration")):
                reason = host_error or "External HTTP E2E client result was not recorded"
                self.summary["stages"]["e2e"] = {"status": "failed", "reason": reason}
                self.infrastructure_failure("e2e", "ExternalClientNotRecorded", reason)
        reason = self.summary.get("error") or host_error or "Blocked by an earlier pipeline stage"
        self.missing_results(reason)
        try:
            stand = Stand(self.artifacts, self.run_id)
            if stand.load_snapshot():
                stand.restore("pipeline-finally")
        except Exception as exc:
            self.summary["cleanup_error"] = safe_error(exc)
            self.infrastructure_failure("cleanup", "StorageRestored", safe_error(exc))
        self.coverage()
        passed = (self.state["prepared"] and not host_error and not self.summary.get("cleanup_error")
                  and self.summary.get("coverage", {}).get("status") != "failed"
                  and all(self.summary["stages"].get(s, {}).get("status") == "passed"
                          for s in ("unit", "integration", "e2e")))
        self.summary.update(status="passed" if passed else "failed", finished_at=time.time())
        history = os.environ.get("DENTOBASE_HISTORY_DIR", "/history")
        try:
            generate_reports(self.artifacts, self.summary, Path(history) if history else None)
        except Exception as exc:
            passed = False
            self.summary.update(status="failed", report_error=safe_error(exc))
            write_json(self.artifacts / "summary.json", self.summary)
            print(f"Report generation failed: {safe_error(exc)}", file=sys.stderr, flush=True)
        self.state["finished"] = True
        self.save()
        print(f"Artifacts: {self.artifacts}; pipeline {'passed' if passed else 'failed'}", flush=True)
        return 0 if passed else 1


def ignore_termination() -> None:
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    signal.signal(signal.SIGINT, signal.SIG_IGN)


def install_signal_handlers() -> None:
    def interrupted(signum: int, _frame: object) -> None:
        ignore_termination()
        raise PipelineInterrupted(f"Pipeline interrupted by signal {signum}")
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGINT, interrupted)


def main() -> int:
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--prepare", action="store_true")
    action.add_argument("--stage", choices=("unit", "integration"))
    action.add_argument("--record-e2e", type=int, metavar="CLIENT_EXIT_CODE")
    action.add_argument("--finish", action="store_true")
    action.add_argument("--cleanup-only", action="store_true")
    parser.add_argument("--error", help="Host/application/client startup failure; valid with --finish")
    args = parser.parse_args()
    if args.error and not args.finish:
        parser.error("--error is only valid with --finish")
    artifacts = Path(os.environ.get("DENTOBASE_ARTIFACTS", "/artifacts")).resolve()
    (artifacts / "logs").mkdir(parents=True, exist_ok=True)
    run_id = os.environ.get("DENTOBASE_RUN_ID", "")
    if not run_id:
        parser.error("DENTOBASE_RUN_ID must identify this disposable stand")
    install_signal_handlers()
    if args.cleanup_only:
        ignore_termination()
        result = {"run_id": run_id, "status": "skipped", "reason": "No complete baseline snapshot"}
        try:
            stand = Stand(artifacts, run_id)
            if stand.load_snapshot():
                stand.restore("outer-runner-finally")
                result.update(status="passed", reason="Baseline restored and verified")
        except Exception as exc:
            result.update(status="failed", reason=safe_error(exc))
        write_json(artifacts / "cleanup-only.json", result)
        print(json.dumps(result), flush=True)
        return 1 if result["status"] == "failed" else 0
    try:
        coordinator = Coordinator(artifacts, run_id)
        if args.prepare:
            return coordinator.prepare()
        if args.stage:
            return coordinator.run_stage(args.stage)
        if args.record_e2e is not None:
            return coordinator.record_e2e(args.record_e2e)
        return coordinator.finish(args.error)
    except Exception as exc:
        print(f"Pipeline control failed: {safe_error(exc)}", file=sys.stderr, flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
