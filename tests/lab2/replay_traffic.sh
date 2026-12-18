#!/usr/bin/env bash
# Separate HTTP client: replay the public API and retain its wire trace.
set -euo pipefail
: "${DENTOBASE_API_URL:?Set DENTOBASE_API_URL to the running HTTP application}"
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
traffic_dir="${DENTOBASE_ARTIFACTS:-/artifacts}/traffic"
mkdir -p "$traffic_dir"

api_endpoint="$(python3 - <<'PY'
import os
import re
from urllib.parse import urlsplit

url = urlsplit(os.environ["DENTOBASE_API_URL"])
if (url.scheme != "http" or not url.hostname or url.username or url.password
        or url.path not in ("", "/") or url.query or url.fragment
        or not re.fullmatch(r"[A-Za-z0-9_.:-]+", url.hostname)):
    raise SystemExit("DENTOBASE_API_URL must be a plain HTTP application origin")
print(url.hostname, url.port or 80)
PY
)"
read -r api_host api_port <<< "$api_endpoint"
capture_pid=""

stop_capture() {
    if [[ -n "$capture_pid" ]]; then
        local pid="$capture_pid"
        capture_pid=""
        if kill -0 "$pid" 2>/dev/null; then
            # Background Bash jobs may inherit ignored SIGINT. SIGTERM also
            # asks tcpdump to flush and close its capture gracefully.
            kill -TERM "$pid" 2>/dev/null || true
            for ((stop_attempt = 0; stop_attempt < 50; stop_attempt++)); do
                if ! kill -0 "$pid" 2>/dev/null; then break; fi
                sleep 0.1
            done
            if kill -0 "$pid" 2>/dev/null; then
                kill -KILL "$pid" 2>/dev/null || true
            fi
        fi
        wait "$pid" 2>/dev/null || true
    fi
}
trap stop_capture EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Capture only public HTTP traffic to the application. No storage credentials,
# database protocol or production library is available to this client.
: > "$traffic_dir/capture.log"
tcpdump --immediate-mode -i any -nn -s 65535 -B 32768 -U -Z root \
    -w "$traffic_dir/capture.pcap" "host $api_host and tcp port $api_port" \
    2>"$traffic_dir/capture.log" &
capture_pid=$!
capture_ready=0
for ((attempt = 0; attempt < 100; attempt++)); do
    if ! kill -0 "$capture_pid" 2>/dev/null; then
        cat "$traffic_dir/capture.log" >&2
        echo "tcpdump exited before capture started." >&2
        exit 1
    fi
    if [[ "$(<"$traffic_dir/capture.log")" == *"listening on"* ]]; then
        capture_ready=1
        break
    fi
    sleep 0.1
done
if (( capture_ready != 1 )); then
    echo "tcpdump did not become ready within 10 seconds." >&2
    exit 1
fi

python3 "$script_dir/replay_http.py" 2>&1 | tee "$traffic_dir/replay.log"
# Wait for the unique final request and its successful HTTP response on disk,
# rather than terminating tcpdump before its capture socket has drained.
python3 - "$traffic_dir" <<'PY'
from pathlib import Path
import sys
import time

directory = Path(sys.argv[1])
path = directory / "capture.pcap"
final_request = (directory / "final-request.txt").read_text().strip().encode("ascii")
deadline = time.monotonic() + 5
while time.monotonic() < deadline:
    data = path.read_bytes() if path.exists() else b""
    final_position = data.rfind(final_request)
    if (b"Lab2 HTTP traffic patient" in data and final_position >= 0
            and b"HTTP/1.1 200" in data[final_position:]):
        break
    time.sleep(0.05)
else:
    raise SystemExit("Capture did not flush the replay's final HTTP response within 5 seconds")
PY
stop_capture

tcpdump -nn -tttt -A -r "$traffic_dir/capture.pcap" \
    >"$traffic_dir/packets.log" 2>"$traffic_dir/decode.log"
python3 - "$traffic_dir" "$DENTOBASE_API_URL" <<'PY'
import json
from pathlib import Path
import re
import struct
import sys

directory = Path(sys.argv[1])
data = (directory / "capture.pcap").read_bytes()
if len(data) < 24:
    raise SystemExit("Traffic capture has no valid PCAP header")
endianness = {b"\xd4\xc3\xb2\xa1": "<", b"\xa1\xb2\xc3\xd4": ">",
              b"\x4d\x3c\xb2\xa1": "<", b"\xa1\xb2\x3c\x4d": ">"}.get(data[:4])
if endianness is None:
    raise SystemExit("Unsupported PCAP format")
offset, packets, captured_bytes = 24, 0, 0
while offset < len(data):
    if offset + 16 > len(data):
        raise SystemExit("Truncated PCAP packet header")
    _, _, length, original_length = struct.unpack_from(endianness + "IIII", data, offset)
    offset += 16
    if not length or length > original_length or offset + length > len(data):
        raise SystemExit("Truncated or invalid PCAP packet data")
    packets += 1
    captured_bytes += length
    offset += length
if packets < 2 or b"POST /api/patients HTTP/1.1" not in data:
    raise SystemExit("Capture does not contain the public patient HTTP request")
if b"Lab2 HTTP traffic patient" not in data or b"LAB2_HTTP_REPLAY_OK_" not in data:
    raise SystemExit("Capture does not contain this replay's request markers")
success = json.loads((directory / "replay-success.json").read_text())
if success.get("status") != "passed":
    raise SystemExit("HTTP replay did not complete")
drops = re.search(r"(\d+) packets dropped by kernel", (directory / "capture.log").read_text())
if drops is None or int(drops.group(1)) != 0:
    raise SystemExit("Traffic capture lost packets; inspect capture.log")
summary = {"packets": packets, "captured_bytes": captured_bytes,
           "pcap_bytes": len(data), "replay_verified": True,
           "kernel_dropped_packets": 0, "protocol": "HTTP/1.1",
           "application_url": sys.argv[2], "requests": success["requests"]}
(directory / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
print(json.dumps(summary))
PY
echo "HTTP traffic evidence: $traffic_dir/capture.pcap and $traffic_dir/http-replay.json"
