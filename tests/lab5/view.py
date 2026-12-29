#!/usr/bin/env python3
"""Start a hidden WSL demonstration stand from Windows."""
import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import re
import subprocess
import time
from urllib.request import ProxyHandler, build_opener


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--run-id', default='demo-' + datetime.now().strftime('%Y%m%d-%H%M%S'))
    parser.add_argument('--distro', default='Ubuntu')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Use run.py --serve --keep-alive inside Linux/WSL')
    if not re.fullmatch(r'[a-z0-9][a-z0-9-]{0,47}', args.run_id) or not re.fullmatch(r'[A-Za-z0-9_.-]+', args.distro):
        parser.error('Invalid run or WSL distribution identifier')
    root = Path(__file__).resolve().parents[2]
    output = root / 'test-results/lab5' / args.run_id
    if output.exists():
        parser.error('Choose a new run-id; existing results are preserved')
    output.parent.mkdir(parents=True, exist_ok=True)
    log = output.parent / (args.run_id + '-viewer.log')
    error_log = output.parent / (args.run_id + '-viewer-error.log')
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    with log.open('w') as stdout, error_log.open('w') as stderr:
        process = subprocess.Popen(['wsl.exe', '-d', args.distro, '--exec', 'python3',
            'tests/lab5/run.py', '--no-build', '--serve', '--keep-alive', '--run-id', args.run_id],
            cwd=root, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr, startupinfo=startup,
            creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
    opener = build_opener(ProxyHandler({}))
    deadline = time.monotonic() + 120
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError('Demonstration startup failed; see ' + str(error_log))
        metadata = output / 'stand.json'
        if metadata.exists():
            state = json.loads(metadata.read_text(encoding='utf-8'))
            if state.get('status') == 'retained':
                try:
                    with opener.open(state['app_url'] + '/health', timeout=3) as response:
                        if response.status == 200:
                            print('Application: ' + state['app_url'])
                            print('Mailpit: ' + state['mail_url'])
                            print('Run ID: ' + args.run_id)
                            print(f'Demo: wsl -d {args.distro} --exec python3 tests/lab5/demo.py --run-id {args.run_id} --interactive')
                            print(f'Stop: wsl -d {args.distro} --exec python3 tests/lab5/run.py --stop {args.run_id}')
                            return
                except OSError:
                    pass
        time.sleep(1)
    raise RuntimeError('The stand did not become ready; see ' + str(log))


if __name__ == '__main__':
    main()
