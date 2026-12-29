#!/usr/bin/env python3
"""Start the retained Grafana viewer in a hidden Windows/WSL session."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run-id', required=True)
    parser.add_argument('--distro', default='Ubuntu')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Use run.py --view RUN_ID --keep-alive in a Linux terminal')
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', args.run_id):
        parser.error('Invalid campaign ID')
    if not re.fullmatch(r'[A-Za-z0-9_.-]+', args.distro):
        parser.error('Invalid WSL distribution name')
    root = Path(__file__).resolve().parents[2]
    output = root / 'test-results/lab4' / args.run_id
    metadata = json.loads((output / 'campaign.json').read_text(encoding='utf-8'))
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    with (output / 'view-wsl.stdout.log').open('w') as stdout, \
            (output / 'view-wsl.stderr.log').open('w') as stderr:
        viewer = subprocess.Popen(['wsl.exe', '-d', args.distro, '--exec', 'python3',
            'tests/lab4/run.py', '--view', args.run_id, '--keep-alive'],
            cwd=root, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr,
            startupinfo=startup,
            creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
    print('Grafana: ' + metadata['grafana_url'])
    print('Background viewer PID: ' + str(viewer.pid))
    print(f'Stop: wsl -d {args.distro} --exec python3 tests/lab4/run.py --stop {args.run_id}')


if __name__ == '__main__':
    main()
