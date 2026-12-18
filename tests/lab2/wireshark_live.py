#!/usr/bin/env python3
"""Display live WSL TCP traffic in Windows Wireshark using a local named pipe."""

import argparse
import ctypes
from ctypes import wintypes
from datetime import datetime
import os
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import threading
import time
import uuid


ROOT = Path(__file__).resolve().parents[2]


class NamedPipe:
    """A byte pipe in nonblocking mode; packet bytes never pass through a shell."""

    def __init__(self):
        self.api = ctypes.WinDLL("kernel32", use_last_error=True)
        self.api.CreateNamedPipeW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD,
            wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
            wintypes.DWORD, wintypes.LPVOID]
        self.api.CreateNamedPipeW.restype = wintypes.HANDLE
        self.api.ConnectNamedPipe.argtypes = [wintypes.HANDLE, wintypes.LPVOID]
        self.api.WriteFile.argtypes = [wintypes.HANDLE, wintypes.LPCVOID,
            wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
        self.api.DisconnectNamedPipe.argtypes = [wintypes.HANDLE]
        self.api.FlushFileBuffers.argtypes = [wintypes.HANDLE]
        self.api.CloseHandle.argtypes = [wintypes.HANDLE]
        self.name = r"\\.\pipe\dentobase-" + uuid.uuid4().hex
        # OUTBOUND | FIRST_PIPE_INSTANCE; BYTE | NOWAIT | REJECT_REMOTE_CLIENTS.
        self.handle = self.api.CreateNamedPipeW(self.name, 0x80002, 0x9,
                                               1, 1024 * 1024, 1024 * 1024, 0, None)
        if self.handle == ctypes.c_void_p(-1).value:
            raise ctypes.WinError(ctypes.get_last_error())

    def connect(self, consumer, timeout=30):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.api.ConnectNamedPipe(self.handle, None):
                return
            error = ctypes.get_last_error()
            if error == 535:  # ERROR_PIPE_CONNECTED
                return
            if error != 536:  # ERROR_PIPE_LISTENING
                raise ctypes.WinError(error)
            if consumer.poll() is not None:
                raise RuntimeError("Wireshark exited before opening the capture pipe; see its log")
            time.sleep(0.05)
        raise RuntimeError("Wireshark did not connect within 30 seconds; see its log")

    def write(self, data, consumer, deadline):
        while True:
            if consumer.poll() is not None:
                raise BrokenPipeError("Wireshark was closed")
            if time.monotonic() >= deadline:
                raise TimeoutError("Capture duration reached")
            written = wintypes.DWORD()
            if not self.api.WriteFile(self.handle, data, len(data), ctypes.byref(written), None):
                error = ctypes.get_last_error()
                if error in (109, 232, 233):
                    raise BrokenPipeError("Wireshark stopped capturing")
                raise ctypes.WinError(error)
            data = data[written.value:]
            if not data:
                return
            if not written.value:
                time.sleep(0.01)

    def close(self):
        if self.handle is not None:
            # Disconnect discards unread bytes. Allow the reader to drain first,
            # with a bound in case its GUI has stopped accepting data.
            flushed = threading.Event()
            handle = self.handle
            def flush():
                self.api.FlushFileBuffers(handle)
                flushed.set()
            threading.Thread(target=flush, daemon=True).start()
            flushed.wait(timeout=3)
            self.api.DisconnectNamedPipe(self.handle)
            self.api.CloseHandle(self.handle)
            self.handle = None


def stop_source(distro, marker, source):
    # Match the exact random argv token: never terminate another capture.
    stop_code = """import os, signal, sys
from pathlib import Path
marker = sys.argv[1].encode()
for path in Path('/proc').glob('[0-9]*/cmdline'):
    try:
        args = path.read_bytes().split(b'\\0')
        if marker in args and args[0].endswith(b'/dumpcap'):
            os.kill(int(path.parent.name), signal.SIGTERM)
    except (OSError, ProcessLookupError):
        pass
"""
    try:
        subprocess.run(["wsl.exe", "-d", distro, "-u", "root", "--exec",
                        "python3", "-c", stop_code, marker],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=15)
        source.wait(timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        source.terminate()
        try:
            source.wait(timeout=5)
        except subprocess.TimeoutExpired:
            source.kill()
    # dumpcap also has its own duration limit if WSL becomes unresponsive.


def main(argv=None, *, headless=False):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--distro", default="Ubuntu", help="WSL distribution running Docker")
    parser.add_argument("--output", type=Path, help="Fresh .pcapng output path")
    parser.add_argument("--duration", type=int, default=300, help="Maximum seconds, 1..3600 (default: 300)")
    parser.add_argument("--port", type=int, action="append",
                        help="TCP port to capture; repeat for several ports (default: 8080)")
    args = parser.parse_args(argv)
    if not 1 <= args.duration <= 3600:
        parser.error("duration must be 1..3600 seconds")
    ports = list(dict.fromkeys(args.port or [8080]))
    if any(not 1 <= port <= 65535 for port in ports):
        parser.error("port must be 1..65535")
    capture_filter = " or ".join("tcp port " + str(port) for port in ports)
    display_filter = " || ".join("tcp.port == " + str(port) for port in ports)
    if os.name != "nt":
        parser.error("Run this helper in Windows PowerShell with py; run the tests separately in WSL")
    if not shutil.which("wsl.exe"):
        parser.error("wsl.exe was not found")
    consumer_path = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Wireshark"
    consumer_path /= "tshark.exe" if headless else "Wireshark.exe"
    if not consumer_path.is_file():
        parser.error("Install Windows Wireshark first: " + str(consumer_path))
    try:
        probe = subprocess.run(["wsl.exe", "-d", args.distro, "-u", "root", "--exec", "dumpcap", "-v"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=20)
    except (OSError, subprocess.TimeoutExpired) as error:
        parser.error("Cannot start WSL dumpcap: " + str(error))
    if probe.returncode:
        parser.error("Cannot run dumpcap in WSL " + args.distro + "; install tshark there and check the distro name")
    suffix = datetime.now().strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8]
    output = (args.output or ROOT / "test-results/wireshark" / ("live-" + suffix + ".pcapng")).resolve()
    source_log = output.with_suffix(".dumpcap.log")
    consumer_log = output.with_suffix(".wireshark.log")
    if any(path.exists() for path in (output, source_log, consumer_log)):
        parser.error("Output or its logs already exist; choose a fresh --output path")
    output.parent.mkdir(parents=True, exist_ok=True)
    pipe, consumer, source = None, None, None
    ready = False
    marker = "DENTOBASE_LIVE_" + uuid.uuid4().hex
    status = 0
    try:
        with source_log.open("xb") as source_stream, consumer_log.open("xb") as consumer_stream:
            pipe = NamedPipe()
            command = [str(consumer_path), "-i", pipe.name, "-n", "-w", str(output)]
            if not headless:
                command += ["-k", "-Y", display_filter, "-S", "-l"]
            consumer = subprocess.Popen(command, stdout=consumer_stream, stderr=subprocess.STDOUT,
                                        creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            pipe.connect(consumer)
            source = subprocess.Popen(["wsl.exe", "-d", args.distro, "-u", "root", "--exec",
                "/usr/bin/dumpcap", "-i", "any", "-f", capture_filter, "-s", "65535",
                "-B", "32", "--capture-comment", marker, "-a", "duration:" + str(args.duration), "-w", "-"],
                stdout=subprocess.PIPE, stderr=source_stream,
                creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
            chunks = queue.Queue(maxsize=16)

            def read_source():
                try:
                    while chunk := source.stdout.read1(65536):
                        chunks.put(chunk)
                finally:
                    chunks.put(None)

            threading.Thread(target=read_source, daemon=True).start()
            deadline = time.monotonic() + args.duration + 10
            while True:
                if consumer.poll() is not None:
                    raise BrokenPipeError("Wireshark was closed")
                try:
                    data = chunks.get(timeout=0.25)
                except queue.Empty:
                    # A zero-byte write detects Stop Capture even on an idle network.
                    pipe.write(b"", consumer, deadline)
                    continue
                if data is None:
                    if source.wait(timeout=5):
                        raise RuntimeError("WSL dumpcap failed; see " + str(source_log))
                    break
                pipe.write(data, consumer, deadline)
                if not ready:
                    ready = True
                    print("LIVE CAPTURE READY: " + capture_filter + " on WSL " + args.distro, flush=True)
                    print("Now run in another WSL terminal: python3 tests/lab2/run.py --no-build", flush=True)
                    print("Stop with Ctrl+C here or Stop Capture in Wireshark. Output: " + str(output), flush=True)
    except (KeyboardInterrupt, BrokenPipeError, TimeoutError) as error:
        print("Capture stopped" + (": " + str(error) if str(error) else ""), flush=True)
        if not ready:
            status = 1
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        print(str(error), file=sys.stderr)
        status = 1
    finally:
        if source is not None:
            stop_source(args.distro, marker, source)
        if pipe is not None:
            pipe.close()
        if consumer is not None and headless:
            try:
                consumer.wait(timeout=10)
            except subprocess.TimeoutExpired:
                consumer.terminate()
                status = 1
        print("Capture: " + str(output), flush=True)
        print("Logs: " + str(source_log) + ", " + str(consumer_log), flush=True)
    return status


if __name__ == "__main__":
    sys.exit(main())
